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

- [ ] **Align the toolchains.** Check Premake generation and compiler and standard library support on Windows, Linux and macOS. Consolidate the C++20 settings in `Mixture/premake5.lua`, `Opal/premake5.lua` and `vendor/premake/customizations/common_config.lua` into one C++23 policy for Mixture, Opal, Editor and Tests. Leave third-party targets on their supported dialects. Verify generated flags, including Metal Objective-C++ files, and build Editor and run Release Tests on all three platforms.
- [ ] **Adopt C++23 in focused changes.** Pilot `std::expected` for asset decoding errors and `std::to_underlying` for enum conversions in metadata. Keep public callers and numeric sidecar values compatible. Use library feature checks where support differs. Cover malformed inputs, existing sidecars and successful reloads. Measure hot paths before adopting ranges or changing allocation behavior.

### Source TODOs

A tracked-file scan found 10 TODOs and no FIXMEs outside vendor and Doxygen configuration. Repeat with `git grep -inE 'TODO|FIXME' -- ':!vendor/**' ':!Doxyfile'`. Locations below are relative to the engine unless marked Editor. Line numbers refer to the baseline.

| When | Location | Action and acceptance |
| --- | --- | --- |
| Before editor tools | Editor ConsolePanel.cpp:17 | Forward logs to a bounded, thread-safe console queue. Verify filtering and clean panel teardown. |
| Before another backend | Window.hpp:55 | Audit callers of the null GetSwapchain stub. Route presentation through the graphics context and deprecate the stub safely. |
| Before another backend | RenderFormats.hpp:199 | Replace the permissive blend default with format and device capability checks. Reject unsupported integer and depth targets. |
| With importers | FileStreamReader.hpp:59 | Add typed reads only for concrete formats. Reject truncated data and oversized lengths. |
| Independent | Application.cpp:135 | Move memory sampling into platform utilities. Distinguish unavailable data from zero usage. |
| When a pass needs multiple versions | RenderGraphBuilder.cpp:47 | Document current write semantics first. If versioning is needed, test old and new readers, ordering and lifetime overlap. |
| With meshes | Vulkan Pipeline.cpp:123 | Support multiple vertex bindings. Draw separate position and attribute streams correctly. |
| After raster parity | Vulkan Pipeline.cpp:166 | Implement sample count negotiation and resolve. Verify 1x and a supported multisample mode. |
| After raster parity | Vulkan Pipeline.cpp:175 | Add stencil state and attachment validation with a masked draw fixture. |
| Measure first | Vulkan Buffer.cpp:27 | Compare mapped writes and staging for frequent updates. Record CPU time and GPU stalls before changing allocation policy. |

## 2. Asset pipeline and editor

[AssetType](Mixture/include/Mixture/Assets/IAsset.hpp) declares texture, mesh, shader, material and scene. [AssetManager](Mixture/src/Mixture/Assets/AssetManager.cpp) registers shader and texture serializers. Use those as the first browser fixtures.

- [ ] **A1 — Asset contracts.** Preserve numeric sidecar IDs, append new types before Count, version file formats and define UUID dependency references. Cover discovery, duplicate IDs, missing dependencies and failed reloads retaining the last working asset.
- [ ] **A2 — Mesh.** After A1, import one static glTF primitive with indices, normals and UVs. Validate ranges before GPU upload. Render the same fixture on Vulkan and Metal and reject malformed input.
- [ ] **A3 — Material.** After A1, serialize shader and texture UUIDs plus reflected parameters. Validate types, surface missing bindings and preserve compatible overrides through shader reload.
- [ ] **A4 — Scene.** After A2 and A3, round-trip entity identity, hierarchy, transforms and asset references. Reopen in a fresh process and verify references survive file moves. Report missing objects without losing the rest of the scene.
- [ ] **B1 — Asset browser.** Start alongside A2 using the registry. Browse folders, filter by name/type and show import failures without loading every asset. Refresh incrementally on external changes.
- [ ] **B2 — Editing.** After B1 and A3, add bounded thumbnail caching, typed drag-and-drop and undoable assignment. Move files with their sidecars and warn before deleting referenced assets. Verify persistence with A4.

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
