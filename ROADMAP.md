# Mixture roadmap

Baseline on 17 December 2026 · master at `fad6adc` · [previous rework](REWORK_PLAN.md)

The first playable milestone is a scene built in the editor. Import a mesh, assign a material, save and reopen the scene, move with a gamepad and trigger a sound. Start with one small fixture shared by the editor, rendering and asset tests. Add scripting and advanced rendering once the fixture works.

Each checkbox is a proposed PR. Split backend work by platform where hardware validation differs. Check off work only when its acceptance criteria are recorded in the PR.

## 0. Restore confidence in checks

[PR #87](https://github.com/BusinessDirt/Mixture/pull/87) merged with all 24 review threads resolved. GitHub reported only Graphify (neutral) on [the final head](https://github.com/BusinessDirt/Mixture/commit/af1bc94). No pull_request Actions run was associated with that SHA. The PR reports earlier passes on separate revisions. There is no evidence of a combined final build. The last commit added an opened-only trigger after the PR was already open.

- [x] **Repair the workflow regression test.** [Matrix tests](Scripts/python/tests/test_workflow_matrix.py) cover missing, all and single-platform inputs, stable check names and native step guards. The workflow now requires XML after tests run and reports cache results.
- [x] **Establish a baseline.** [PR #88, run 50006255892](https://github.com/BusinessDirt/Mixture/actions/runs/50006255892) matched head `497ec021385abff330d3baccd59f64628a67d418` and checked out merge `58abe5cf047d6701da8a837fd878e521d84e1c2d`. Quick checks passed in 15s. All three jobs passed Build Tests and Run Tests. Each downloaded results.xml reported zero failures and errors. The opened-only trigger remains in place.

| Runner | Duration | Premake cache | Compiler cache | XML tests | First failure |
| --- | --- | --- | --- | --- | --- |
| ubuntu-24.04 | 9m 59s | Cold | Cold | 130 | None |
| windows-2022 | 7m 31s | Cold | n/a | 130 | None |
| macos-15 | 8m 09s | Cold | n/a | 142 | None |

## 1. C++23 modernization and source backlog

Local implementation and verification on 18 December 2026. The PR acceptance boxes remain open until the results are recorded in a PR. Windows and Linux still need native builds and tests for this revision. The Phase 0 run predates these changes.

- [ ] **Align the toolchains.** Mixture, Opal, Editor and Tests share [one Premake policy](vendor/premake/customizations/common_config.lua). Premake 5 beta 8 generated C++23 for GCC and Xcode, including Metal Objective-C++, and `stdcpplatest` for VS 2022, which lacks the final C++23 setting. Checked all three configurations for all four targets. Third-party dialects remain unchanged. Build Editor and run Release Tests natively on Windows and Linux to complete verification.
- [ ] **Adopt C++23 in focused changes.** [Sidecar decoding](Mixture/src/Mixture/Assets/AssetSerializer.cpp) uses `std::expected` internally and `std::to_underlying` for persisted types. Feature checks diagnose unsupported libraries. The public bool API and numeric IDs are unchanged. Tests cover legacy CRLF records, malformed fields, bounded reads, concurrent access and reloads.

[PR #89](https://github.com/BusinessDirt/Mixture/pull/89) merged the implementation. [Run 50380850561](https://github.com/BusinessDirt/Mixture/actions/runs/50380850561) built and ran Tests on all three platforms at PR head `b7a65fa`. Editor builds were skipped and later fixes were outside that run. See the [revision audit](docs/superpowers/plans/2026-12-31-roadmap.md).

### Source backlog implementation

The ten original source items are implemented. The [graphics guide](Tests/GRAPHICS.md) contains hardware test commands and upload measurements.

| Area | Behavior and evidence |
| --- | --- |
| Editor console | A synchronized spdlog observer retains 1,024 entries of up to 4,096 bytes each. A worker-thread test checks eviction, filtering and detach. |
| Window | Presentation already used the graphics context. No caller used the deprecated null swapchain accessor. |
| Blending | Integer, depth and unknown formats fail eligibility. Vulkan checks optimal tiling features and Metal validates native formats and pipeline creation. |
| File reads | Sidecar lines are bounded to 4,096 bytes. Short raw reads and oversized records fail. |
| Memory sampling | Platform utilities return optional resident MiB. The editor and benchmark distinguish unavailable data from zero. |
| Graph versions | Write retains the original handle. WriteNewVersion creates a separate transient texture. Tests verify reader ordering and overlapping lifetimes. |
| Vertex input | Location-to-binding maps support independently packed streams. The hardware fixture draws separate position and color buffers. |
| Multisampling | Device negotiation selects a common count. Graph writes track color resolve targets. The fixture checks single-sample and multisample output. |
| Stencil | Combined depth/stencil targets support masked comparisons and replacement. The fixture verifies both sides of a scissored mask. |
| Vulkan uploads | Three trials per path measured CPU submission, fence wait and GPU time on an M2. Integrated GPU uniforms prefer mapped writes with staging fallback. |

### Local checks

On an Apple M2 with Xcode 26 and Apple Clang 17, Release Tests and Editor built. All 152 native tests passed with Metal validation and the Khronos Vulkan validation layer enabled, including the opt-in MoltenVK readback fixture. Normal and shader-recovery editor smoke runs passed. All 45 Python tests passed.

## 2. Asset pipeline and editor

[AssetType](Mixture/include/Mixture/Assets/IAsset.hpp) declares texture, mesh, shader, material and scene. [AssetManager](Mixture/src/Mixture/Assets/AssetManager.cpp) registers shader and texture serializers. It also registers RuntimeAssetSerializer for version 1 mesh and material fixtures. Use these alongside shaders and textures for browser tests.

- [ ] **A1 — Asset contracts.** Preserve numeric sidecar IDs, append new types before Count, version file formats and define UUID dependency references. Cover discovery, duplicate IDs, missing dependencies and failed reloads retaining the last working asset.
- [ ] **A2 — Mesh.** After A1, import one static glTF primitive with indices, normals and UVs. Validate ranges before GPU upload. Render the same fixture on Vulkan and Metal and reject malformed input.
- [ ] **A3 — Material.** After A1, serialize shader and texture UUIDs plus reflected parameters. Validate types, surface missing bindings and preserve compatible overrides through shader reload.
- [ ] **A4 — Scene.** After A2 and A3, round-trip entity identity, hierarchy, transforms and asset references. Reopen in a fresh process and verify references survive file moves. Report missing objects without losing the rest of the scene.
- [ ] **B1 — Asset browser.** Start alongside A2 using the registry. Browse folders, filter by name/type and show import failures without loading every asset. Refresh incrementally on external changes.
- [ ] **B2 — Editing.** After B1 and A3, add bounded thumbnail caching, typed drag-and-drop and undoable assignment. Move files with their sidecars and warn before deleting referenced assets. Verify persistence with A4.

### Runtime streaming

Follow the [runtime pipeline design](docs/superpowers/specs/2026-12-30-runtime-pipeline-design.md). Complete Phase 1 (frame loop and frame retirement) and Phase 2 (render graph and resource handoffs) before Phase 3 (asset streaming). Build continuous streaming first. Reserve the large-world API in Phase 3 so callers can adopt finer residency without changing asset identity or frame scheduling.

- [ ] **S1 — Continuous streaming.** After A1–A3, prioritize whole assets by visibility and distance. Bound decoded bytes, staging space, uploads per frame and GPU residency. Keep a fallback or the last good version available during loading and reload. Test eviction with delayed GPU completion and verify that background requests never block frame submission.
- [x] **S2 — Large-world API placeholders.** Ship with S1. Document request, cancellation, capability and residency queries, including thread ownership and completion semantics. Allow a UUID plus a whole asset, texture mip range or mesh LOD as the target. Distinguish desired from resident detail. Accept priorities from external spatial or predictive providers. Until partial residency is supported, report it explicitly and allow callers to opt into whole-asset fallback. Test both paths with a mock provider.
- [ ] **S3 — Large-world streaming.** After S2 and A4, add spatial demand, predictive prefetch and independently readable mip and LOD data. Exercise rapid camera reversals under fixed CPU and GPU budgets. Verify obsolete requests cannot replace newer data, in-flight resources survive eviction and existing whole-asset callers work unchanged. Reuse the frame loop and render graph contracts.

**S1 evidence, 31 December 2026.** Runtime fixtures support whole meshes and materials. CameraReversalDuringShaderReload replayed demand 71 → 72 → 73 → 72 → 71 under a 2,354-byte resident payload limit and separate 64 MiB pending budget. Initial combined shader and mesh drain took 26.768 ms in one run. PinnedEviction, StaleUpload and native TransferRead passed. Keep S1 open until A1–A3 asset authoring and import checks are complete.

**S2 evidence.** [ResidencyManager](Mixture/include/Mixture/Assets/ResidencyManager.hpp) exposes range and LOD requests. SharedDemand, MockSpatialProvider and Detach covered cancellation, unsupported detail, explicit whole-asset fallback and subscription lifetime. S3 remains future work.

See the [macOS runtime checks](Tests/Benchmarks/runtime-pipeline.md) for timing, limitations and hardware coverage.

## 3. Independent runtime features

- [ ] **Controllers.** Assume gamepads. Add device discovery, connect/disconnect events, normalized axes, dead zones and action bindings alongside keyboard and mouse. Simulate disconnect while moving and verify no stuck action or input leakage while editing text.
- [ ] **Sound.** After A1, add an AudioClip type and short WAV decoding. Separate device lifetime, mixing and playback handles from asset decoding. Support silent operation without a device and play, loop, stop and volume controls. Verify unload during playback and shutdown. Follow with scene emitters, spatial audio and streaming for long clips.
- [ ] **Play mode.** After A4, run a disposable scene copy. Bind movement and sound to actions. Stop and restart twice without persisting runtime edits, duplicated listeners or active voices.
- [ ] **Follow-up candidates.** Add transform undo/redo, prefab overrides and animation in separate proposals once scene identity and serialization are stable. Prioritize using the fixture's authoring bottlenecks.

## 4. Authoring code in the editor

- [ ] **Shader editor.** After console integration and A3, edit Slang, display file and line diagnostics, preview reflected parameters and debounce recompilation. An invalid edit must keep the previous pipeline drawing. A corrected edit must update the preview without restarting.
- [ ] **Scripting runtime.** After play mode, compare embedded runtimes on deployment, debugging and reload behavior. Bind a small API for entity identity, transforms, input and sound. Run create/update/destroy callbacks only in play mode. Isolate exceptions and invalidate stale entity references.
- [ ] **Script editor.** Register script assets, attach by UUID and persist exposed properties. Show diagnostics in the console. Verify a broken edit can be corrected and reloaded without duplicate callbacks. Require explicit trust before running project code.

## 5. Rendering expansion

This track can run alongside editor work. Establish a raster reference before measuring ray tracing.

- [ ] **R1 — Capability model.** Define device limits and optional features. Exercise unsupported paths on Vulkan and Metal. Capture reference images, frame time and GPU memory for the fixture on named hardware.
- [ ] **R2 — D3D12 bootstrap.** Slang already selects DXIL. The graphics and ImGui context factories still reject D3D12. Add Windows build support, adapter selection, device, queue, swapchain, fences and resize. Present a clear frame with the debug layer clean.
- [ ] **R3 — D3D12 rendering.** Implement resource uploads, descriptor lifetimes, reflection-driven root signatures, pipeline state and render graph barriers. Draw the fixture, integrate ImGui and verify resize, hot reload and frame retirement against R1.
- [ ] **R4 — Ray tracing prototype.** After R1 and A2, choose one supported device and backend. Build per-mesh and per-scene acceleration structures, update moving instances and implement ray-traced shadows behind a capability flag. Keep raster shadows available. Compare output, GPU time and memory on the same scene. DXR depends on R3.
- [ ] **R5 — Portability.** Port the proven effect to additional supported Vulkan, Metal or D3D12 devices. Record per-device limitations and confirm unsupported hardware still renders through the fallback.

## Documentation organization

- [ ] Keep README.md as the entry point and ROADMAP.md as the active plan. Fix the placeholder build badge and refresh backend coverage. Archive REWORK_PLAN.md under docs/history once open items are reconciled.
- [ ] Keep [.github/BUILD.md](.github/BUILD.md) and the [PR template](.github/pull_request_template.md) near the workflow. Correct the manual-only guidance and explain the difference between named checks and executed tests.
- [ ] Index [threading](Mixture/THREADING.md), [graphics verification](Tests/GRAPHICS.md) and [watcher benchmarks](Tests/Benchmarks/watcher-shutdown.md) from docs/README.md. Keep operational instructions beside the code they describe. Link new architecture decisions from the index and check relative links after moves.
