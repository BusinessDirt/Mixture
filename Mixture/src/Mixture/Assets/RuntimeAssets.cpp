#include "mxpch.hpp"
#include "Mixture/Assets/GltfImporter.hpp"
#include "Mixture/Assets/RuntimeAssets.hpp"

#include "Mixture/Assets/Shaders/SlangShaderReflector.hpp"
#include <charconv>
#include <bit>
#include <utility>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <span>
#include <iterator>
#include <string_view>
#include <stdexcept>

namespace Mixture
{
	namespace
	{
		bool ReadBinding(std::istream& input, std::string_view expected, uint64_t& id)
		{
			std::string type, value;
			if (!(input >> type >> value) || type != expected)
				return false;
			const auto end = value.data() + value.size();
			const auto result = std::from_chars(value.data(), end, id);
			return result.ec == std::errc{} && result.ptr == end && id != 0;
		}

		Ref<IAsset> DecodeMaterial(std::istream& input, const AssetMetadata& metadata)
		{
			uint64_t shader, texture;
			std::string parameter, type;
			float roughness;
			if (!ReadBinding(input, "Shader", shader) || !ReadBinding(input, "Texture", texture) ||
				shader == texture || !(input >> parameter >> type >> roughness) ||
				parameter != "Roughness" || type != "float" || !std::isfinite(roughness))
				return nullptr;
			auto material = CreateRef<RuntimeMaterial>(metadata.FilePath.filename().string(), metadata.ID, shader, texture);
			material->SetRoughness(roughness);
			return material;
		}

		Ref<IAsset> DecodeSurface(std::istream& input, const AssetMetadata& metadata)
		{
			uint64_t shader, texture;
			std::string token;
			unsigned count;
			if (!ReadBinding(input, "Shader", shader) || !(input >> token) || token != "Texture" ||
				!ReadBinding(input, "albedo", texture) || texture == shader ||
				!(input >> token >> count) || token != "Parameters" || !count || count > SurfaceFields.size())
				return nullptr;
			auto surface = CreateRef<RuntimeMaterial>(metadata.FilePath.filename().string(), metadata.ID, shader, texture);
			auto bytes = std::as_writable_bytes(std::span(&surface->GetData(), 1));
			for (unsigned entry = 0; entry < count; ++entry)
			{
				std::string name, type;
				if (!(input >> name >> type))
					return nullptr;
				const auto field = std::ranges::find(SurfaceFields, name, &SurfaceField::Name);
				if (field == SurfaceFields.end() || field->Type != type)
					return nullptr;
				const auto bit = 1u << (field - SurfaceFields.begin());
				if (surface->AuthoredFields & bit)
					return nullptr;
				surface->AuthoredFields |= bit;
				for (size_t i = 0; i < field->Width; ++i)
				{
					float value;
					if (!(input >> value) || !std::isfinite(value))
						return nullptr;
					std::memcpy(bytes.data() + field->Offset + i * sizeof(float), &value, sizeof(value));
				}
			}
			return surface;
		}

		Ref<IAsset> DecodeTriangle(std::istream& input, const AssetMetadata& metadata)
		{
			auto mesh = CreateRef<MeshAsset>(metadata);
			int vertices, indices;
			if (!(input >> vertices >> indices) || vertices != std::ssize(mesh->Vertices) ||
				indices != std::ssize(mesh->Indices))
				return nullptr;
			for (auto& vertex : mesh->Vertices)
			{
				for (auto values : {std::span<float>(vertex.Position), std::span<float>(vertex.Normal),
									std::span<float>(vertex.UV)})
					for (auto& value : values)
						if (!(input >> value) || !std::isfinite(value))
							return nullptr;
			}
			for (auto& index : mesh->Indices)
			{
				int value;
				if (!(input >> value) || value < 0 || value >= vertices)
					return nullptr;
				index = static_cast<uint32_t>(value);
			}
			return mesh;
		}
	} // namespace

	auto PackSurface(const MaterialData& data, uint32_t authored, const ShaderReflectionData& reflection)
		-> std::expected<std::array<std::byte, sizeof(MaterialData)>, std::string>
	{
		std::array<std::byte, sizeof(MaterialData)> output{};
		const auto bytes = std::as_bytes(std::span(&data, 1));
		const auto block = std::ranges::find(reflection.UniformBuffers, "u_Material", &ShaderReflectionData::Resource::Name);
		if (block == reflection.UniformBuffers.end() || block->Set != 1 || block->Binding != 0 || block->Count != 1 || block->Size > output.size())
			return std::unexpected("Missing or incompatible u_Material at set 1 binding 0");
		uint32_t written = 0;
		for (size_t i = 0; i < SurfaceFields.size(); ++i)
		{
			const auto& field = SurfaceFields[i];
			const auto member = std::ranges::find(reflection.SurfaceMembers, field.Name, &ShaderReflectionData::SurfaceMember::Name);
			if (member == reflection.SurfaceMembers.end())
			{
				if (authored & (1u << i))
					return std::unexpected("Missing material field " + std::string(field.Name));
				continue;
			}
			const auto size = sizeof(float) * field.Width;
			const bool paddedEmission = field.Name == "emissionColor" && member->FloatCount == 4;
			if ((!paddedEmission && field.Width != member->FloatCount) || member->Offset % 4 ||
				member->Offset > block->Size || size > block->Size - member->Offset)
				return std::unexpected("Incompatible material field " + std::string(field.Name));
			const auto mask = ((1u << field.Width) - 1u) << (member->Offset / 4);
			if (mask & written)
				return std::unexpected("Overlapping material fields");
			written |= mask;
			std::memcpy(output.data() + member->Offset, bytes.data() + field.Offset, size);
		}
		if (reflection.Material.Mode == RHI::MaterialMode::Indexed)
		{
			constexpr auto offset = offsetof(MaterialData, MapIndex);
			if (block->Size < offset + sizeof(uint32_t) || (written & (1u << (offset / 4))))
				return std::unexpected("Incompatible texture index");
			std::memcpy(output.data() + offset, &data.MapIndex, sizeof(data.MapIndex));
		}
		return output;
	}

	Ref<IAsset> RuntimeAssetSerializer::Load(const Vector<char>& data, const AssetMetadata& metadata)
	{
		if (metadata.Type == AssetType::Mesh && metadata.FilePath.extension() == ".glb")
		{
			auto result = ImportGlb(std::as_bytes(std::span(data)), metadata);
			if (!result)
			{
				OPAL_WARN("AssetManager", "Mesh {}: {}", metadata.FilePath.string(), result.error());
				return nullptr;
			}
			return *result;
		}
		if (!metadata.ID.IsValid() || data.size() > 4096)
			return nullptr;
		std::istringstream input(std::string(data.begin(), data.end()));
		input.imbue(std::locale::classic());
		std::string type, version;
		if (!(input >> type >> version) || (version != "1" && !(version == "2" && metadata.Type == AssetType::Material)) || type != Utils::AssetTypeToString(metadata.Type))
			return nullptr;
		Ref<IAsset> result;
		if (metadata.Type == AssetType::Material)
			result = version == "2" ? DecodeSurface(input, metadata) : DecodeMaterial(input, metadata);
		else if (metadata.Type == AssetType::Mesh)
			result = DecodeTriangle(input, metadata);
		return result && (input >> std::ws).eof() ? result : nullptr;
	}

	void RuntimeAssetSerializer::Save(const std::filesystem::path& path, const Ref<IAsset>& asset)
	{
		const auto material = std::dynamic_pointer_cast<RuntimeMaterial>(asset);
		if (!material || !std::isfinite(material->GetRoughness()))
			throw std::invalid_argument("Expected a finite runtime material");
		const auto& [shader, texture] = material->Dependencies;
		if (!shader.ID.IsValid() || !texture.ID.IsValid() || shader.ID == texture.ID)
			throw std::invalid_argument("Invalid shader or texture UUID");
		std::ostringstream record;
		record.imbue(std::locale::classic());
		record << std::setprecision(std::numeric_limits<float>::max_digits10);
		if (!material->AuthoredFields)
			record << "Material 1 Shader " << static_cast<uint64_t>(shader.ID)
				   << " Texture " << static_cast<uint64_t>(texture.ID)
				   << " Roughness float " << material->GetRoughness();
		else
		{
			if (material->AuthoredFields >> SurfaceFields.size())
				throw std::invalid_argument("Unknown material field");
			record << "Material 2 Shader " << static_cast<uint64_t>(shader.ID)
				   << " Texture albedo " << static_cast<uint64_t>(texture.ID)
				   << " Parameters " << std::popcount(material->AuthoredFields);
			const auto bytes = std::as_bytes(std::span(&std::as_const(*material).GetData(), 1));
			for (size_t index = 0; index < SurfaceFields.size(); ++index)
			{
				if (!(material->AuthoredFields & (1u << index)))
					continue;
				const auto& field = SurfaceFields[index];
				record << ' ' << field.Name << ' ' << field.Type;
				for (size_t i = 0; i < field.Width; ++i)
				{
					float value;
					std::memcpy(&value, bytes.data() + field.Offset + i * sizeof(float), sizeof(value));
					if (!std::isfinite(value))
						throw std::invalid_argument("Non-finite material override");
					record << ' ' << value;
				}
			}
		}
		auto temporary = path;
		temporary += "." + std::to_string(static_cast<uint64_t>(UUID())) + ".tmp";
		std::ofstream output;
		output.exceptions(std::ios::badbit | std::ios::failbit);
		output.open(temporary, std::ios::out | std::ios::noreplace);
		try
		{
			output << record.str() << '\n';
			output.close();
			std::filesystem::rename(temporary, path);
		}
		catch (...)
		{
			output.exceptions(std::ios::goodbit);
			if (output.is_open())
				output.close();
			std::error_code error;
			std::filesystem::remove(temporary, error);
			throw;
		}
	}
} // namespace Mixture
