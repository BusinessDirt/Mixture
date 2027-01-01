#include "mxpch.hpp"
#include "Mixture/Scene/SceneDocument.hpp"
#include "Mixture/Assets/AssetRegistry.hpp"
#include "Mixture/Scene/Scene.hpp"
#include "Mixture/Scene/Entity.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace Mixture
{
	namespace
	{
		constexpr uint32_t MaxRecords = 16384;
		constexpr uint32_t MaxName = 4096;

		// Explicit widths keep padding, GLM alignment and native handle representations off disk.
		class Archive
		{
		public:
			explicit Archive(std::span<const char> input) : m_Input(input) {}

			explicit Archive(Vector<char>& output) : m_Output(&output) {}

			void Number(uint32_t& value)
			{
				if (m_Output)
				{
					if (m_Output->size() > SceneFileLimit - 4)
						throw std::invalid_argument("Scene exceeds size limit");
					for (unsigned shift = 0; shift < 32; shift += 8)
						m_Output->push_back(static_cast<char>(value >> shift));
					return;
				}
				if (m_Input.size() < 4)
					throw std::invalid_argument("Truncated scene");
				value = 0;
				for (unsigned i = 0; i < 4; ++i)
					value |= static_cast<uint32_t>(static_cast<uint8_t>(m_Input[i])) << (8 * i);
				m_Input = m_Input.subspan(4);
			}

			void Identity(UUID& id)
			{
				auto lo = static_cast<uint32_t>(static_cast<uint64_t>(id));
				auto hi = static_cast<uint32_t>(static_cast<uint64_t>(id) >> 32);
				Number(lo);
				Number(hi);
				id = UUID((static_cast<uint64_t>(hi) << 32) | lo);
			}

			void Text(std::string& text)
			{
				if (text.size() > MaxName)
					throw std::invalid_argument("Scene name too long");
				auto length = static_cast<uint32_t>(text.size());
				Number(length);
				if (length > MaxName)
					throw std::invalid_argument("Scene name too long");
				if (m_Output)
				{
					if (m_Output->size() > SceneFileLimit - length)
						throw std::invalid_argument("Scene exceeds size limit");
					m_Output->insert(m_Output->end(), text.begin(), text.end());
				}
				else
				{
					if (length > m_Input.size())
						throw std::invalid_argument("Truncated scene name");
					text.assign(m_Input.data(), length);
					m_Input = m_Input.subspan(length);
				}
				if (text.contains('\0'))
					throw std::invalid_argument("Invalid name");
			}

			void Scalar(float& value)
			{
				auto bits = std::bit_cast<uint32_t>(value);
				Number(bits);
				value = std::bit_cast<float>(bits);
				if (!std::isfinite(value))
					throw std::invalid_argument("Non-finite scene value");
			}

			template <typename T>
			void Components(T& values)
			{
				for (int i = 0; i < values.length(); ++i)
					Scalar(values[i]);
			}

			void Flag(bool& flag)
			{
				uint32_t value = flag;
				Number(value);
				if (value > 1)
					throw std::invalid_argument("Invalid scene flag");
				flag = value != 0;
			}

			void Record(SceneRecord& r)
			{
				Identity(r.ID);
				Identity(r.Parent);
				Text(r.Tag.Name);
				Flag(r.Tag.Active);
				Components(r.Transform.Position);
				Components(r.Transform.Rotation);
				Components(r.Transform.Scale);
				if (std::abs(glm::length(r.Transform.Rotation) - 1.f) > 0.001f)
					throw std::invalid_argument("Invalid rotation");
				Flag(r.HasRenderer);
				if (r.HasRenderer)
				{
					Identity(r.Mesh);
					Identity(r.MaterialID);
					Flag(r.Enabled);
					Components(r.Surface.AlbedoColor);
					Scalar(r.Surface.Roughness);
					Scalar(r.Surface.Metallic);
					Components(r.Surface.Tiling);
					Components(r.Surface.EmissionColor);
					Scalar(r.Surface.EmissionIntensity);
				}
				bool camera = r.Camera.has_value();
				Flag(camera);
				if (camera)
				{
					if (!r.Camera)
						r.Camera.emplace();
					auto& c = *r.Camera;
					Scalar(c.Fov);
					Scalar(c.NearClip);
					Scalar(c.FarClip);
					Scalar(c.AspectRatio);
					Flag(c.Primary);
					Flag(c.FixedAspectRatio);
					if (c.NearClip <= 0 || c.FarClip <= c.NearClip || c.Fov <= 0 || c.Fov >= 180 || c.AspectRatio <= 0)
						throw std::invalid_argument("Invalid camera");
				}
				bool light = r.Light.has_value();
				Flag(light);
				if (light)
				{
					if (!r.Light)
						r.Light.emplace();
					auto& l = *r.Light;
					auto type = static_cast<uint32_t>(l.Type);
					Number(type);
					if (type > static_cast<uint32_t>(LightType::Spot))
						throw std::invalid_argument("Invalid light type");
					l.Type = static_cast<LightType>(type);
					Components(l.Color);
					Scalar(l.Intensity);
					Scalar(l.Range);
					Scalar(l.SpotAngle);
					Flag(l.Enabled);
				}
			}

			void Document(SceneDocument& document)
			{
				uint32_t magic = 0x4353584d, version = 3;
				Number(magic);
				Number(version);
				if (magic != 0x4353584d || (version < 1 || version > 3))
					throw std::invalid_argument("Unknown scene format");
				Text(document.Name);
				if (document.Records.size() > MaxRecords)
					throw std::invalid_argument("Too many entities");
				auto count = static_cast<uint32_t>(document.Records.size());
				Number(count);
				if (count > MaxRecords || (!m_Output && count > m_Input.size() / 76))
					throw std::invalid_argument("Invalid entity count");
				if (!m_Output)
					document.Records.resize(count);
				for (auto& record : document.Records)
				{
					Record(record);
					if (version >= 2)
						Identity(record.TriggerClip);
					if (version >= 3)
					{
						Identity(record.ScriptID);
						if (record.ScriptParameters.size() > 32)
							throw std::invalid_argument("Too many script parameters");
						auto total = static_cast<uint32_t>(record.ScriptParameters.size());
						Number(total);
						if (total > 32)
							throw std::invalid_argument("Too many script parameters");
						if (m_Output)
						{
							for (const auto& entry : record.ScriptParameters)
							{
								auto key = entry.first;
								auto value = entry.second;
								if (key.empty() || key.size() > 64)
									throw std::invalid_argument("Invalid script parameter");
								Text(key);
								Scalar(value);
							}
						}
						else
							for (uint32_t i = 0; i < total; ++i)
							{
								std::string key;
								float value = 0;
								Text(key);
								Scalar(value);
								if (key.empty() || key.size() > 64 || !record.ScriptParameters.emplace(key, value).second)
									throw std::invalid_argument("Invalid script parameter");
							}
					}
				}
				if (!m_Input.empty())
					throw std::invalid_argument("Trailing scene data");
			}

		private:
			std::span<const char> m_Input;
			Vector<char>* m_Output = nullptr;
		};

		void ValidateHierarchy(const SceneDocument& document)
		{
			std::unordered_map<UUID, UUID> parents;
			for (const auto& record : document.Records)
				if (!record.ID.IsValid() || !parents.emplace(record.ID, record.Parent).second)
					throw std::invalid_argument("Duplicate or invalid entity ID");
			for (const auto& record : document.Records)
			{
				auto id = record.ID;
				size_t depth = 0;
				while (parents.contains(id))
				{
					if (++depth > 256)
						throw std::invalid_argument("Cyclic or excessively deep scene hierarchy");
					id = parents.at(id);
				}
			}
		}
	} // namespace

	size_t SceneDocument::GetMemoryUsage() const
	{
		size_t bytes = sizeof(*this) + Name.capacity() + Records.capacity() * sizeof(SceneRecord);
		for (const auto& record : Records)
		{
			bytes += record.Tag.Name.capacity();
			// std::map does not expose node size. Charge the key capacity plus
			// storage for the pair, three links, tree color and alignment.
			for (const auto& parameter : record.ScriptParameters)
				bytes += sizeof(parameter) + 4 * sizeof(void*) + parameter.first.capacity() + 1;
		}
		return bytes;
	}

	auto CaptureScene(Scene& scene) -> Ref<SceneDocument>
	{
		auto document = CreateRef<SceneDocument>();
		document->Name = scene.GetName();
		for (auto entity : scene.GetAllEntities())
		{
			auto& r = document->Records.emplace_back();
			r.ID = entity.GetUUID();
			if (const auto parent = entity.GetParent(); parent.IsValid())
				r.Parent = parent.GetUUID();
			r.Tag = entity.GetComponent<TagComponent>();
			r.Transform = entity.GetComponent<TransformComponent>();
			if (const auto* mesh = entity.TryGetComponent<MeshRendererComponent>())
			{
				r.HasRenderer = true;
				r.Enabled = mesh->Enabled;
				r.Mesh = mesh->MeshID;
				if (!r.Mesh.IsValid() && !mesh->MeshPath.empty())
				{
					r.Mesh = AssetRegistry::Get().FindByPath(AssetType::Mesh, mesh->MeshPath).ID;
					if (!r.Mesh.IsValid())
						throw std::invalid_argument("Unresolved mesh path: " + mesh->MeshPath);
				}
				r.MaterialID = mesh->MaterialID;
				r.TriggerClip = mesh->TriggerClip;
				r.ScriptID = mesh->ScriptID;
				r.ScriptParameters = mesh->ScriptParameters;
				if (mesh->MaterialAsset)
					r.Surface = static_cast<const Material&>(*mesh->MaterialAsset).GetData();
			}
			if (const auto* camera = entity.TryGetComponent<CameraComponent>())
				r.Camera = *camera;
			if (const auto* light = entity.TryGetComponent<LightComponent>())
				r.Light = *light;
		}
		std::ranges::sort(document->Records, {}, [](const SceneRecord& r)
						  { return static_cast<uint64_t>(r.ID); });
		return document;
	}

	auto InstantiateScene(const SceneDocument& document) -> std::expected<Ref<Scene>, std::string>
	{
		try
		{
			ValidateHierarchy(document);
			auto scene = Scene::Create(document.Name);
			std::unordered_map<UUID, Entity> entities;
			for (const auto& r : document.Records)
			{
				auto entity = scene->CreateEntityWithUUID(r.ID, r.Tag.Name);
				entity.GetComponent<TagComponent>() = r.Tag;
				entity.GetComponent<TransformComponent>() = r.Transform;
				if (r.HasRenderer)
				{
					auto& mesh = entity.AddComponent<MeshRendererComponent>();
					mesh.MeshID = r.Mesh;
					mesh.MaterialID = r.MaterialID;
					mesh.TriggerClip = r.TriggerClip;
					mesh.ScriptID = r.ScriptID;
					mesh.ScriptParameters = r.ScriptParameters;
					mesh.Enabled = r.Enabled;
					mesh.MaterialAsset->GetData() = r.Surface;
					for (const auto& [id, type] : {std::pair{r.Mesh, AssetType::Mesh}, std::pair{r.MaterialID, AssetType::Material}})
						if (id.IsValid() && !AssetRegistry::Get().Matches(id, type))
							OPAL_WARN("Scene", "Entity {} missing {} {}", static_cast<uint64_t>(r.ID), Utils::AssetTypeToString(type), static_cast<uint64_t>(id));
				}
				if (r.Camera)
					entity.AddComponent<CameraComponent>(*r.Camera);
				if (r.Light)
					entity.AddComponent<LightComponent>(*r.Light);
				entities.emplace(r.ID, entity);
			}
			for (const auto& r : document.Records)
				if (r.Parent.IsValid())
				{
					if (entities.contains(r.Parent))
						entities.at(r.ID).SetParent(entities.at(r.Parent));
					else
						OPAL_WARN("Scene", "Missing parent {}", static_cast<uint64_t>(r.Parent));
				}
			return scene;
		}
		catch (const std::exception& error)
		{
			return std::unexpected(error.what());
		}
	}

	Ref<IAsset> SceneSerializer::Load(const Vector<char>& data, const AssetMetadata& metadata)
	{
		if (metadata.Type != AssetType::Scene || data.empty() || data.size() > SceneFileLimit)
			return nullptr;
		try
		{
			auto result = CreateRef<SceneDocument>();
			result->ID = metadata.ID;
			Archive{std::span<const char>(data)}.Document(*result);
			ValidateHierarchy(*result);
			return result;
		}
		catch (const std::invalid_argument& error)
		{
			OPAL_WARN("Scene", "{}", error.what());
			return nullptr;
		}
	}

	void SceneSerializer::Save(const std::filesystem::path& path, const Ref<IAsset>& asset)
	{
		auto scene = std::dynamic_pointer_cast<SceneDocument>(asset);
		if (!scene)
			throw std::invalid_argument("Expected scene document");
		ValidateHierarchy(*scene);
		Vector<char> bytes;
		auto snapshot = *scene;
		Archive{bytes}.Document(snapshot);
		auto temp = path;
		temp += "." + std::to_string(static_cast<uint64_t>(UUID())) + ".tmp";
		std::ofstream output(temp, std::ios::binary | std::ios::noreplace);
		if (!output)
			throw std::runtime_error("Cannot create temporary scene");
		output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
		output.close();
		std::error_code error;
		if (output)
		{
			std::filesystem::rename(temp, path, error);
			if (!error)
				return;
		}
		std::filesystem::remove(temp);
		throw std::runtime_error("Could not replace scene file");
	}

	auto ReadSceneFile(const std::filesystem::path& path) -> std::expected<Ref<SceneDocument>, std::string>
	{
		std::ifstream input(path, std::ios::binary | std::ios::ate);
		const auto length = input.tellg();
		if (length <= 0 || length > static_cast<std::streamoff>(SceneFileLimit))
			return std::unexpected("Missing or oversized scene");
		Vector<char> bytes(static_cast<size_t>(length));
		if (!input.seekg(0).read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
			return std::unexpected("Incomplete scene read");
		AssetMetadata metadata{0, AssetType::Scene, path};
		if (AssetSerializer::HasMetadata(path) && (!AssetSerializer::TryLoadMetadata(path, metadata) || metadata.Type != AssetType::Scene))
			return std::unexpected("Invalid scene sidecar");
		auto document = std::dynamic_pointer_cast<SceneDocument>(SceneSerializer{}.Load(bytes, metadata));
		if (!document)
			return std::unexpected("Invalid scene document");
		return document;
	}
} // namespace Mixture
