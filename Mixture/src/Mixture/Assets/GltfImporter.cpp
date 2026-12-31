#include "mxpch.hpp"
#include "Mixture/Assets/GltfImporter.hpp"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string_view>

namespace Mixture
{
	namespace
	{
		// Charge cumulative allocations, including parser temporaries already freed.
		void* Allocate(void* user, size_t bytes)
		{
			auto& remaining = *static_cast<size_t*>(user);
			if (bytes > remaining)
				return nullptr;
			remaining -= bytes;
			return std::malloc(bytes);
		}

		bool Fits(const cgltf_accessor* accessor, cgltf_type type, cgltf_component_type component)
		{
			if (!accessor || !accessor->buffer_view || accessor->is_sparse || accessor->normalized ||
				accessor->type != type || accessor->component_type != component || !accessor->count)
				return false;
			const auto& view = *accessor->buffer_view;
			const auto element = cgltf_calc_size(type, component);
			const auto alignment = cgltf_component_size(component);
			if (!alignment || !element || view.has_meshopt_compression || !view.buffer ||
				view.offset > view.buffer->size || view.size > view.buffer->size - view.offset ||
				accessor->offset > view.size || element > view.size - accessor->offset ||
				accessor->offset % alignment || (view.offset + accessor->offset) % alignment ||
				accessor->stride < element || accessor->stride % alignment)
				return false;
			if (view.stride && (type == cgltf_type_scalar || view.stride > 252 || view.stride % 4))
				return false;
			return accessor->count - 1 <= (view.size - accessor->offset - element) / accessor->stride;
		}

		bool Read(const cgltf_accessor* attribute, size_t index, std::span<float> out)
		{
			return cgltf_accessor_read_float(attribute, index, out.data(), out.size()) &&
				   std::ranges::all_of(out, [](float v)
									   { return std::isfinite(v); });
		}
	} // namespace

	auto ImportGlb(std::span<const std::byte> bytes, const AssetMetadata& metadata)
		-> std::expected<Ref<MeshAsset>, std::string>
	{
		if (!metadata.ID.IsValid() || metadata.Type != AssetType::Mesh || bytes.size() < 28 ||
			bytes.size() > GlbInputLimit || bytes.size() % 4)
			return std::unexpected("Invalid GLB metadata or size");
		uint32_t length;
		std::memcpy(&length, bytes.data() + 8, sizeof(length));
		if (length != bytes.size())
			return std::unexpected("GLB file length mismatch");

		size_t remaining = GlbScratchLimit;
		cgltf_options options{};
		options.type = cgltf_file_type_glb;
		options.memory.alloc_func = Allocate;
		options.memory.free_func = [](void*, void* ptr)
		{ std::free(ptr); };
		options.memory.user_data = &remaining;
		cgltf_data* parsed = nullptr;
		if (cgltf_parse(&options, bytes.data(), bytes.size(), &parsed) != cgltf_result_success)
			return std::unexpected("Invalid GLB or parser budget exceeded");
		const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> doc(parsed, cgltf_free);
		if (!doc->asset.version || std::string_view(doc->asset.version) != "2.0" ||
			doc->buffers_count != 1 || doc->buffers[0].uri || !doc->bin ||
			doc->bin_size < doc->buffers[0].size || doc->bin_size - doc->buffers[0].size > 3 ||
			doc->bin_size % 4 || static_cast<const std::byte*>(doc->bin) + doc->bin_size != bytes.data() + bytes.size() ||
			doc->extensions_required_count || doc->skins_count || doc->animations_count ||
			doc->meshes_count != 1 || doc->meshes[0].primitives_count != 1)
			return std::unexpected("Expected one static glTF 2.0 mesh and an embedded buffer");

		const auto& primitive = doc->meshes[0].primitives[0];
		const auto* indices = primitive.indices;
		if (primitive.type != cgltf_primitive_type_triangles || primitive.targets_count ||
			primitive.has_draco_mesh_compression || !indices || indices->count % 3 ||
			!(Fits(indices, cgltf_type_scalar, cgltf_component_type_r_8u) ||
			  Fits(indices, cgltf_type_scalar, cgltf_component_type_r_16u) ||
			  Fits(indices, cgltf_type_scalar, cgltf_component_type_r_32u)))
			return std::unexpected("Expected indexed triangles with unsigned scalar indices");

		const auto* position = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
		const auto* normal = cgltf_find_accessor(&primitive, cgltf_attribute_type_normal, 0);
		const auto* uv = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);
		if (!Fits(position, cgltf_type_vec3, cgltf_component_type_r_32f) ||
			!Fits(normal, cgltf_type_vec3, cgltf_component_type_r_32f) ||
			!Fits(uv, cgltf_type_vec2, cgltf_component_type_r_32f) ||
			position->count != normal->count || position->count != uv->count)
			return std::unexpected("Invalid POSITION, NORMAL or TEXCOORD_0 range or format");
		if (position->count * sizeof(MeshAsset::Vertex) + indices->count * sizeof(uint32_t) > 4 * bytes.size())
			return std::unexpected("GLB geometry exceeds decode budget");

		// Borrow the validated BIN chunk without invoking cgltf's external file loader.
		doc->buffers[0].data = const_cast<void*>(doc->bin);
		auto mesh = CreateRef<MeshAsset>(metadata);
		auto vertices = mesh->ResizeVertices(position->count);
		auto elements = mesh->ResizeIndices(indices->count);
		for (size_t i = 0; i < vertices.size(); ++i)
		{
			auto& vertex = vertices[i];
			if (!Read(position, i, vertex.Position) || !Read(normal, i, vertex.Normal) || !Read(uv, i, vertex.UV))
				return std::unexpected("Invalid or non-finite vertex");
		}
		for (size_t i = 0; i < elements.size(); ++i)
		{
			const auto value = cgltf_accessor_read_index(indices, i);
			if (value >= vertices.size())
				return std::unexpected("Triangle index outside vertex range");
			elements[i] = static_cast<uint32_t>(value);
		}
		return mesh;
	}
} // namespace Mixture
