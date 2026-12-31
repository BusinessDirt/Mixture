# Asset pipeline implementation plan

> For agentic workers, use superpowers:executing-plans one PR at a time. All boxes describe future work.

**Goal** — Import and reopen a single indexed triangle by UUID.

**Architecture** — Extend RuntimeAssetSerializer and AssetManager. Worker results own CPU bytes. Publish validated revisions on the application thread. Reuse one asset root across browser, renderer and process tests.

**Tech stack** — Premake, C++23, Google Test, Python and the platform tools in each task.

**Spec** — [Roadmap](../../../ROADMAP.md) and [execution order and common gates](2026-12-31-execution-index.md).

## Global constraints

Apply the index gates to every task. Names below are proposed additions unless identified as existing. Paths use the index roots. Each PR owns its tests and evidence.

## Review focus

- Conflicting sidecars retain the first mapping.
- Overflowing glTF offsets fail before allocation.
- A missing optional texture keeps a drawable fallback.
- An incompatible shader edit preserves the previous pipeline.
- A cyclic scene never replaces the open scene.

## A1 · verify the existing contract

**Files** — H/Assets/{IAsset,RuntimeAssets}.hpp, M/Assets/{AssetSerializer,AssetRegistry,AssetManager,AssetDependencies,RuntimeAssets}.cpp, T/AssetTests.cpp, Tests/include/RuntimeFixtures.hpp.

**Interfaces** — Retain `AssetRegistry::IndexSidecars`, `RuntimeAssetSerializer::Load` and `AssetDependency`. Start from bc7c631 or confirm equivalent explicit IDs. No second enum migration.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// RuntimeFixtureIdentities, RejectsConflictingGUIDsAndPaths
EXPECT_EQ(static_cast<int>(AssetType::Scene), 5);
EXPECT_FALSE(registry.RegisterAsset({42, AssetType::Mesh, "other"}));
// FailedReload
EXPECT_EQ(after.GetMagic(), before.GetMagic());
```

- [ ] Replay Pressure, RuntimeFixtureRoundTrip, MissingRequiredRejectsMaterial, OptionalMissing, RejectsInvalidRuntimeFixtures and FailedReload. Add a nested folder with valid, orphan and wrong-folder sidecars. Assert only the valid UUID resolves and no payload reads occur.
- [ ] Keep GUID nonzero, types 1–5 contiguous and Count excluded. Material 1 requires a shader and a distinct texture UUID whose resolution is optional. Preserve the 4096-byte v1 bound. Document version rejection and move-with-sidecar rules.
- [ ] Verify the XML case names and legacy CRLF behavior. Record existing coverage without rewriting passing code.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## A2 · import and draw one static primitive

**Files** — New H/Assets/GltfImporter.hpp, M/Assets/GltfImporter.cpp, Tests/Fixtures/Playable/triangle.glb, Scripts/python/PlayableFixture.py. Edit Tests/include/RuntimeFixtures.hpp, H/Assets/RuntimeAssets.hpp, M/Assets/{RuntimeAssets,AssetManager,AssetFileResolver}.cpp, H/Scene/Components.hpp, H/Render/SceneRenderer.hpp, M/Render/SceneRenderer.cpp, E/{MainLayer,UILayer}.cpp, EI/EditorContext.hpp, T/{AssetTests,SceneRendererTests,GraphicsTests,VulkanGraphicsTests}.cpp, Mixture/premake5.lua.

**Interfaces** — Propose `auto ImportGlb(std::span<const std::byte> bytes, const AssetMetadata& metadata) -> std::expected<Ref<MeshAsset>, std::string>`. Accept binary glTF 2.0 with one embedded BIN chunk. Use a pinned, license-reviewed cgltf parser with external reads disabled. Preserve v1 triangle loading and the legacy SceneRenderer::AddPass signature.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// GlbFixtureMatchesRuntimeTriangle
ASSERT_TRUE(result);
EXPECT_EQ((*result)->Indices[2], 2u);
EXPECT_FLOAT_EQ((*result)->Vertices[2].UV[0], 0.5f);
// GlbRangeOverflow
EXPECT_FALSE(ImportGlb(overflow, metadata));
EXPECT_EQ(uploadCount, 0u);
```

- [ ] Generate the checked-in GLB from the triangle coordinates in RuntimeFixtures.hpp. Compare every position, normal, UV and index to the existing decoded triangle. For isolated renderer tests stage it as Mesh/triangle.glb with UUID 71 in a temporary root. Use version 1 material 72, shader 101 and texture 102 until A3 upgrades the material. Copy the existing Default.slang and generate a 1×1 white TGA. Never modify checkout sidecars.
- [ ] Start with one indexed TRIANGLES primitive. Validate declared lengths, aligned offsets, checked stride × count, equal attribute counts, finite float VEC3/VEC3/VEC2, unsigned indices within bounds and a multiple of three. Reject external URIs, sparse, skinned, compressed and unsupported inputs explicitly. Cap parser allocations and decoded bytes against the executor reservation.
- [ ] Add an Import Mesh command in UILayer using an owned source path and a project-relative destination. Defer through EditorContext. Decode before publishing a file, reject conflicting destinations and preserve existing UUIDs on reimport. Use the synchronized metadata writer, clean up failed new imports and publish one catalog change. Test the editor command on an empty mesh folder and again with corrupted input. The fixture harness supplies a deterministic UUID allocator for fresh imports. Production uses the normal allocator.
- [ ] Keep legacy fixed arrays intact. Add owned variable geometry and read-only vertex/index span accessors selecting imported or legacy data. Replace sizeof-array assumptions in upload, pin accounting and candidate budgets with checked span byte sizes. Add a four-vertex, six-index in-memory variant to expose truncation.
- [ ] Resolve Mesh UUIDs before extraction. Freeze immutable vertex/index pins and count on SceneDraw. Declare both graph buffer reads with upload readiness. Bind per draw and issue indexed commands only for resident geometry. Preserve procedural draws and skip missing imported geometry with diagnostics. No registry lookup during recording.
- [ ] Compare covered and background pixels from the same GLB against the legacy triangle in separate Metal and Vulkan validation runs. Delay upload and frame completion independently. Require zero invalid draws and intact old pins. Split native fixes by backend.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## A3 · reflected material authoring

**Files** — H/Assets/RuntimeAssets.hpp, M/Assets/{RuntimeAssets,AssetDependencies,AssetManager}.cpp, M/Assets/Shaders/SlangShaderReflector.cpp, H/Render/Material.hpp, M/Render/{Material,PipelineCache,SceneRenderer}.cpp, T/{AssetTests,SceneRendererTests,RenderGraphTests}.cpp, Scripts/python/PlayableFixture.py.

**Interfaces** — Add `auto ValidateOverrides(const MaterialOverrides& values, const MaterialSchema& schema) -> std::expected<void, std::string>` in H/Render/Material.hpp. Schema entries own name, scalar kind, vector width and reflected byte offset. Overrides store named typed values independently of offsets.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// MaterialReloadByName
EXPECT_FLOAT_EQ(reordered.GetRoughness(), 0.625f);
EXPECT_FALSE(ValidateOverrides(wrongWidth, schema));
// MissingOptionalTexture
EXPECT_TRUE(drawUsesFallback);
```

- [ ] Read Material 1 unchanged. Define Material 2 with shader UUID, named texture UUIDs and sorted name/type/value entries using round-trip float precision. Reject duplicates, invalid IDs, nonfinite values, unknown required bindings and out-of-bounds writes. Test truncated and unsupported versions.
- [ ] Derive schema from reflection. Repack by name and type after reload. Preserve compatible values across offset changes, use declared defaults for optional additions and report incompatible names. Validate the candidate pipeline and bindings before swapping. Retire the old revision with its last frame.
- [ ] Extend the shared root with Material/surface and a known override. Write via a sibling temporary file and replace only on successful close. Check unchanged original on injected write failure.
- [ ] Round-trip UUIDs and overrides, break and repair Slang, verify prior pixels on failure and changed pixels after successful publication on both backends.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## A4 · save and reopen after B2

**Files** — New H/Scene/SceneDocument.hpp, M/Scene/SceneDocument.cpp, M/Assets/SceneSerializer.cpp, Scripts/python/SmokePlayable.py. Edit H/Scene/{Scene,Components}.hpp, M/Scene/Scene.cpp, M/Assets/AssetManager.cpp, E/{MainLayer,UILayer}.cpp, EI/EditorContext.hpp, T/{AssetTests,EditorContextTests,SceneRendererTests}.cpp.

**Interfaces** — Add `auto CaptureScene(const Scene& scene) -> SceneDocument` and `auto InstantiateScene(const SceneDocument& document) -> std::expected<Ref<Scene>, std::string>`. SceneSerializer handles owned records only. Register Scene type 5. Instantiate on the owner thread.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// SceneRoundTripAfterMove
EXPECT_EQ(reopenedMeshID, UUID(71));
EXPECT_EQ(reopenedMaterialID, UUID(72));
EXPECT_EQ(reopenedParentID, originalParentID);
// SceneCycle
EXPECT_FALSE(InstantiateScene(cycle));
```

- [ ] Define Scene 1 with bounded, length-prefixed UTF-8 names, stable UUIDs, parent UUID or zero, active flag, local position, quaternion, scale, mesh and material IDs, camera and light data. Sort records by UUID. Reject duplicate IDs, cycles, truncation, invalid transforms and unknown versions before mutation.
- [ ] Create entities with preserved IDs, then link parents and resolve typed references. Preserve unresolved IDs and report missing objects while loading valid siblings. Keep missing parents as diagnosed roots. Save via temporary replacement. Update MainLayer and EditorContext together only after success.
- [ ] Add Save/Open commands. Drive process A to import and assign through editor commands, save and exit. Move mesh and material with sidecars. Process B starts with a fresh catalog and reports IDs, hierarchy, transforms and draw outcome. Repeat with one dependency missing and with a corrupt scene.
- [ ] Run `python3 Scripts/python/SmokePlayable.py --editor "$EDITOR" --scenario reopen` after adding the harness. Require two distinct processes, stable UUIDs, a matching draw and no loss of unaffected entities. Keep B2 persistence open until this passes.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.
