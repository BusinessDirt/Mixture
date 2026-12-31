#pragma once

#include "Mixture/Assets/AssetSerializer.hpp"
#include "Mixture/Render/Material.hpp"

#include "Mixture/Render/RHI/IBuffer.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <span>

namespace Mixture
{
	enum class DependencyKind : uint8_t
	{
		Required,
		Optional,
		Streaming,
		BuildOnly
	};

	/** Version 1 references carry persistent identity, never handle magic. */
	struct AssetDependency
	{
		UUID ID = 0;
		AssetType Type = AssetType::None;
		DependencyKind Kind = DependencyKind::Required;
	};

	/** Version 1 surface stores one float override and two typed bindings. */
	class RuntimeMaterial final : public Material
	{
	public:
		RuntimeMaterial(const std::string& name, UUID id, UUID shader, UUID texture)
			: Material(name, id), Dependencies{AssetDependency{shader, AssetType::Shader},
											   AssetDependency{texture, AssetType::Texture, DependencyKind::Optional}}
		{
		}

		const std::array<AssetDependency, 2> Dependencies;
	};

	/** Owned CPU data for the version 1 static triangle, ready for staged upload. */
	class MeshAsset final : public IAsset
	{
	public:
		struct Vertex
		{
			std::array<float, 3> Position;
			std::array<float, 3> Normal;
			std::array<float, 2> UV;
		};

		explicit MeshAsset(const AssetMetadata& metadata)
			: m_ID(metadata.ID), m_Name(metadata.FilePath.filename().string())
		{
		}

		UUID GetID() const override
		{
			return m_ID;
		}

		AssetType GetType() const override
		{
			return AssetType::Mesh;
		}

		const std::string& GetName() const override
		{
			return m_Name;
		}

		size_t GetMemoryUsage() const override
		{
			return sizeof(*this) + m_Name.capacity() + m_ImportedVertices.capacity() * sizeof(Vertex) + m_ImportedIndices.capacity() * sizeof(uint32_t);
		}

		/** Shared GPU pins, immutable after application-thread publication. Empty in CPU-only loads. */
		Ref<RHI::IBuffer> VertexBuffer, IndexBuffer;
		std::array<Vertex, 3> Vertices{};
		std::array<uint32_t, 3> Indices{};

		/** Borrowed geometry, valid for the retained lifetime of a published mesh. */
		std::span<const Vertex> VertexData() const
		{
			return m_ImportedVertices.empty() ? std::span<const Vertex>(Vertices) : std::span<const Vertex>(m_ImportedVertices);
		}

		std::span<const uint32_t> IndexData() const
		{
			return m_ImportedIndices.empty() ? std::span<const uint32_t>(Indices) : std::span<const uint32_t>(m_ImportedIndices);
		}

		/** Decoder only, before publication. Three-element data uses the legacy arrays. */
		std::span<Vertex> ResizeVertices(size_t count)
		{
			if (count == Vertices.size())
				return Vertices;
			m_ImportedVertices.resize(count);
			return m_ImportedVertices;
		}

		std::span<uint32_t> ResizeIndices(size_t count)
		{
			if (count == Indices.size())
				return Indices;
			m_ImportedIndices.resize(count);
			return m_ImportedIndices;
		}

	private:
		Vector<Vertex> m_ImportedVertices;
		Vector<uint32_t> m_ImportedIndices;
		UUID m_ID;
		std::string m_Name;
	};

	/** Worker-safe CPU decoder. Malformed or unsupported data returns null. */
	class RuntimeAssetSerializer final : public AssetSerializer
	{
	public:
		Ref<IAsset> Load(const Vector<char>& data, const AssetMetadata& metadata) override;

		/** Save a version 1 material on the owning thread. Throws on invalid input or I/O failure. */
		void Save(const std::filesystem::path& path, const Ref<IAsset>& asset) override;
	};
} // namespace Mixture
