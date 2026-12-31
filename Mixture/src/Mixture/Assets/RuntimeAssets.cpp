#include "mxpch.hpp"
#include "Mixture/Assets/RuntimeAssets.hpp"

#include <charconv>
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
    }

    Ref<IAsset> RuntimeAssetSerializer::Load(const Vector<char>& data, const AssetMetadata& metadata)
    {
        if (!metadata.ID.IsValid() || data.size() > 4096)
            return nullptr;
        std::istringstream input(std::string(data.begin(), data.end()));
        input.imbue(std::locale::classic());
        std::string type, version;
        if (!(input >> type >> version) || version != "1" || type != Utils::AssetTypeToString(metadata.Type))
            return nullptr;
        Ref<IAsset> result;
        if (metadata.Type == AssetType::Material)
            result = DecodeMaterial(input, metadata);
        else if (metadata.Type == AssetType::Mesh)
            result = DecodeTriangle(input, metadata);
        return result && (input >> std::ws).eof() ? result : nullptr;
    }

    void RuntimeAssetSerializer::Save(const std::filesystem::path& path, const Ref<IAsset>& asset)
    {
        const auto material = std::dynamic_pointer_cast<RuntimeMaterial>(asset);
        if (!material || !std::isfinite(material->GetRoughness()))
            throw std::invalid_argument("Expected a version 1 runtime material");
        const auto& [shader, texture] = material->Dependencies;
        if (!shader.ID.IsValid() || !texture.ID.IsValid() || shader.ID == texture.ID)
            throw std::invalid_argument("Invalid shader or texture UUID");
        std::ofstream output;
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output.imbue(std::locale::classic());
        output.open(path);
        output << "Material 1 Shader " << static_cast<uint64_t>(shader.ID)
               << " Texture " << static_cast<uint64_t>(texture.ID)
               << " Roughness float " << std::setprecision(std::numeric_limits<float>::max_digits10)
               << material->GetRoughness() << '\n';
        output.close();
    }
}
