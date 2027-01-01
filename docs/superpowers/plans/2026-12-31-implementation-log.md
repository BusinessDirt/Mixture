# Playable integration evidence

Base de6b7c7. One integration branch, codex/playable-integration. Each phase merges locally before the single PR to master. See [execution index](2026-12-31-execution-index.md) for commands and sequencing.

## Verification prerequisites

Branch codex/playable-verification. The workspace test initially failed because Opal, Tests and Editor were absent. The Release exporter now writes one database for four first-party targets and restricts forced mxpch.hpp inclusion to Mixture. The regression covers flag isolation and dependency exclusion.

Local Apple M2, macOS 26.5, Xcode 26.0, Apple Clang 17, Vulkan SDK 1.4.335.0 and MoltenVK 1.4.0. Commands from the index used for each local batch include both BuildNative.py targets, Python discovery and the five-shader [graphics validation invocation](../../../Tests/GRAPHICS.md) with Metal debug layer, Vulkan synchronization validation and Release XML. The SDK's MoltenVK ICD and explicit layer paths were selected.

- Premake compdb exported 84 Mixture, 12 Tests, 9 Editor and 2 Opal commands. LLVM 23.1.8 clang-tidy processed MainLayer.cpp, AssetTests.cpp, AssetRegistry.cpp and Opal/Log.cpp. Three pre-existing AssetTests style and copy diagnostics. No C++ edits in this batch.
- Python 49 passed, native XML 279 passed, zero failures, errors or skips. Editor built. actionlint 1.7.12 passed on .github/workflows/build.yml.
- Pending native Windows and Ubuntu, hosted macOS and final PR evidence. No automatic trigger changes. The historical plan stays at its current location pending reconciliation of native graphics and latency evidence.

## A1 asset identity

Reapplied the explicit 1–5 wire values from bc7c631 without its documentation history. Added a nested catalog regression for repeat discovery, mismatched type, orphan metadata and absent metadata. Existing duplicate, failed-reload and malformed records tests remain enabled. clang-format passed on IAsset.hpp and AssetDiscoveryTests.cpp. clang-tidy passed on the new unit and AssetSerializer.cpp with the changed header selected. Both Release targets built. Python 49 passed, native 280 passed with validation and no skips.

## A2 CPU import and upload sizing

GltfTests.MatchesLegacyTriangle failed before implementing the GLB path. The 832-byte generated fixture now matches every legacy attribute. Interleaved four-vertex geometry, six indices, malformed accessors, invalid indices and truncated files are covered. The pinned MIT cgltf dependency has no external loading path in the importer. Limit source to 16 MiB, parser allocations to 8 MiB and decoded geometry to four times the file size. Preserve the old 4096-byte text limit.

Ran the common validation and format gates. LLVM modernization produced invalid range calls in the test, corrected before verification. Excluded unrelated automatic modernization in existing files. AssetManager::Decode intentionally takes ownership so the moved compressed buffer dies before the reservation is released. The local suppression documents that lifetime. clang-tidy passed on GltfImporter.cpp, RuntimeAssets.cpp, AssetManager.cpp and GltfTests.cpp. Both Release builds passed. Python 49 passed, native XML 283 passed without skips. These checks do not establish native GLB draw parity.

## A2 indexed drawing

MissingMeshDoesNotDrawProceduralGeometry failed before extraction was changed. The revised path freezes resident mesh buffers, declares vertex and index reads in the frame graph and issues indexed draws with the original UVs. The editor primitive supplies UVs for the common shader layout. The shared hardware test initially exposed the old vertex stride and a borrowed-list import mismatch. It now loads the GLB and verifies indexed material pixels on Metal and MoltenVK, including parallel recording. The borrowed test list uses raw buffer imports and explicit reads. The application uses retained imports with resource history.

Local run passed 285 native tests with validation and 49 Python tests. Release Editor built. Normal and recovery SmokeEditor.py passed with the documented macOS saved-state argument. clang-format passed on changed first-party C++ files. clang-tidy passed on SceneRenderer, RenderGraphBuilder, SceneRendererTests, MainLayer, GraphicsTests and VulkanGraphicsTests after moving the Tests Metal include from the Xcode-only filter to the macOS filter. Native Vulkan remains pending.

## A2 editor import

Content Browser accepts a local .glb source path. One async import validates the owned bytes before creating the project file. Existing destinations are protected, and validating a file in place reuses its identity. Registration and deferred scene insertion run on the application thread. On detach the panel joins the import. ImportProtectsExistingPayloadAndIdentity passed including malformed input cleanup. Both builds, format checks, clang-tidy on the four affected translation units, 49 Python tests and 286 validated native tests passed. Automated GUI input and a fresh-process authoring run remain pending.

## B1 catalog browser

Branch codex/playable-browser. Moved directory traversal off the draw thread. A single background scan per second observes registry and metadata changes and sends changed and removed rows to the panel. It reads no asset payloads. Name and type filters search under the current folder. Hidden sidecars, nested folders, unchanged scans, lost metadata and deletion are covered by AssetBrowserTests. This still polls the directory tree. It does not add a second engine subscription. Detach joins the scan before resetting the model.

Initial smoke found duplicate registration when applying a scan. Browsing is now read-only. Both normal and shader recovery smoke passed after this change. Release builds passed, Python 49 passed, validated native 287 passed, zero skips. Format and tidy passed for the model, panel and regression test. Interactive filter and large-tree performance checks remain pending.

## A3 material documents

Branch codex/playable-materials. NamedFieldsRoundTripAndFailedSaveRetainsFile initially failed on the old loader. Version 2 now supports named albedo texture and six typed PBR properties. Version 1 reads and writes remain available. The writer validates before publishing through a same-directory temporary. Slang reflection provides field names, widths and byte offsets. Validate before publishing replacement shaders and repack the frozen surface on draw. Use a frame-retained pipeline table indexed by shader identity and material mode. Keep the pass arena trivially destructible.

The shared fixture stages IDs 71, 72, 101 and 102 in a new root only. Fresh tests cover reordered fields, missing, nonfinite and malformed values, invalid widths, failed saves and all three Default.slang Vulkan compiler variants. The normal and recovery editor smoke runs passed. No Windows or native Linux GPU evidence yet.

Both Release builds, clang-format, clang-tidy on all five changed units, 50 Python and 291 validated native cases passed without skips.

## B2 editing

Branch codex/playable-editing. Typed drops resolve IDs at the edit boundary. Undo and redo retain at most 128 changes and reset on scene replacement. Visible texture tickets are limited to 32. The LRU retains 64 12×12 RGBA previews in CPU storage, avoiding native descriptor lifetimes. The browser confirms recovery-folder moves and displays current scene references. Moves check type roots, UUIDs and collisions and roll back if the second rename fails.

The assignment and preview batch passed 293 native tests. The subsequent paired-move batch passed 294. Each built Release Tests and Editor and passed 50 Python cases. clang-format and clang-tidy ran on touched files. The existing TagComponent const-reference constructor is kept for public API compatibility despite modernize-pass-by-value. No global suppression. Collision, identity, traversal and recovery covered. An injected second-rename failure and fresh-process persistence still need evidence.

## A4 scene persistence

codex/playable-scenes. Bounded little-endian Scene 1 snapshots, checked hierarchy and components, UUID references and same-directory replacement. File commands swap the scene after reconstruction. The first fixture run exposed GLFW changing the macOS project directory. Keep the launch directory and retain the existing bundled asset fallback.

Release Tests and Editor built. 296 native XML tests without skips, 50 Python, normal and recovery smoke, clang-format and clang-tidy passed. Ran python3 Scripts/python/SmokePlayable.py --editor bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor --scenario reopen with Metal validation. A new process retained the scene bytes, parent, transform and IDs after both file pairs moved, and extracted indexed geometry with authored fields while rendering. This does not verify final pixel color or physical input. Only Main.mxscene has UI commands. Windows and Linux still pending.

## controllers

codex/playable-controllers. Actions.hpp absent at baseline. Poll mapped GLFW devices each frame to avoid owning the global joystick callback. Left stick or WASD moves and south or Space triggers. Tested radial clamp, finite bounds, disconnect, capture and edge retention across ticks. Release builds, 299 native XML cases, 50 Python, reopen, format and clang-tidy passed. Physical device, focus and unplug still pending. Playback consumes actions in the play slice.

## sound

codex/playable-sound. Mixer.hpp absent at baseline. Add AudioClip ID 6 and generated click 103. PCM16 mono or stereo at 48 kHz only, 2 MiB maximum. Sixteen atomic voice slots bound producer work and avoid callback locks and reference destruction. Pinned miniaudio 0.11.23 under MIT No Attribution with upstream hash and preserved vendor whitespace. Release builds, 302 native XML cases, 50 Python, reopen, format and clang-tidy passed. Exact offline samples, end, stop, loop, capacity and stale handle covered. Audible device, platform-specific teardown and non-macOS builds pending.

## play

codex/playable-play. Scene 2 reads version 1 and stores the trigger clip UUID. Assign exactly one active mesh a clip. Play clones the world and swaps contexts at frame boundaries. Stop joins audio and restores selection and undo. Release builds, 303 XML cases, 50 Python, format, clang-tidy, normal and recovery smoke passed. Ran python3 Scripts/python/SmokePlayable.py --editor bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor --scenario play. Three sessions after reopen and paired moves each advanced 0.2 units in 12 ticks with one nonzero offline click. Original position, scene bytes and UUIDs unchanged. Physical controller and audible device remain open. No milestone checkbox advanced.

## retirement

codex/playable-retirement. PartialSubmitRetainsSlot injects a third submission failure after two accepted physical queues. Both completion orders held pins and prevented early reset. Existing TickSequence, RecordingThrows, FlushThenSkip, shutdown futures and missing drawable tests passed. Release builds, 304 validated XML cases, 51 Python, clang-format and clang-tidy passed. BenchmarkEditor.measure on the Release editor, Metal default UI, 120 warmup and 600 measured. Slot wait median/p95/p99 ms 0.01369/0.01988/0.02383, image acquisition 7.4245/7.6961/8.8552, publication 0.02635/0.041/0.05413. Serial queue and join zero. No event-to-present samples. Synthetic rejection does not verify native device loss.

## handoffs

codex/playable-handoffs. Replayed existing graph contracts on the same source revision as the 304 native and 51 Python tests. Four Metal benchmark modes passed workload assertions. See Tests/Benchmarks/playable-handoffs.md for commands, results and limitations. No C++ changed. Retain existing pooled fallback. Native distinct queue families, committed GPU bytes and all-mode pixel comparison remain open.

## pressure

codex/playable-pressure. S1 replay. Measured two decoded triangle payloads at 524 bytes before admission. With that resident cap and 64 MiB pending, obsolete submission completed last and only one revision committed. CameraReversalDuringShaderReload recorded 2450 bytes versus historical 2354 and first residency 28907 us. Do not infer a speedup. No native GPU pressure or cold/warm distribution from this fake upload. Release builds, 305 XML, 51 Python, reopen, format and clang-tidy passed.

## residency

codex/playable-residency. S2 regression only. Overflow, zero range, unsupported last valid range, explicit whole fallback, desired detail, cancellation and priority passed with existing SharedDemand, MockSpatialProvider and Detach. Release builds, 306 native XML cases and 51 Python passed. Format and clang-tidy clean. No partial capabilities advertised.

## chunks

codex/playable-chunks. S3 partial. python3 Scripts/python/CookPlayable.py Tests/Fixtures/Playable/triangle.mxch generated two independent square RGBA levels and two triangle GLBs, versioned with backward-only dependencies. ReplaceCookedLevel uses worker reads and existing upload/pin publication. Up to two new spatial replacements per boundary, four-unit bounded prediction, nearest instance and 8–10 hysteresis. ObsoleteRange exercised 16 requests at 64 KiB resident and 64 MiB pending with CPU assets. Existing whole calls unchanged and generic sparse capabilities remain disabled. Release builds, 310 native XML cases, 52 Python, play smoke, format and clang-tidy passed. Hardware GPU budget, speculative bytes, latency distributions, arbitrary texture formats and sparse residency unverified. Header formatting follows .clang-format.

## shaders

codex/playable-shaders. Preview coalesces a 250 ms burst and keeps last good reflection. Open registered Slang files by drag or Default.slang. The panel rejects conflicting saves, emits diagnostics to the console and supports jumping from its own diagnostic. Successful saves use normal watcher activation. Both builds, 311 XML, 52 Python, format and clang-tidy passed. ShaderBurst synthetic preview, reopen and watcher normal/recovery smoke passed. Full panel interaction, line selection against platform diagnostic formats and pixel validation after repair remain unverified.

## scripts

Historical result superseded by the C# migration below. codex/playable-scripts. Lua 5.4.8 core plus lauxlib pinned by verified archive digest. Upstream whitespace preserved. See scripting-runtime.md for decision. Wren reviewed at API level only. No script libraries opened. Denied by default. Generation checks, protected callbacks, instruction and memory caps, candidate reload. Broken instance isolation, infinite loop, stale entity, failed reload and denied execution passed. 313 validated native XML cases, 52 Python, Release Editor, reopen and first-party formatting and tidy passed. No Windows/Linux runtime verification.

## script-editor

codex/playable-script-editor. Script is ID 7. Scene 3 reads versions 1 and 2, stores per-player script UUID and up to 32 named float properties, preserving unrecognized names. Drop registered scripts for inspection. Syntax checking does not execute. File menu grants execution only for next Play. Reopened scene test covers denied and trusted sessions, broken reload, repair, duplicate stop, unknown parameter and unchanged authoring scene. Release builds, 314 native cases, 52 Python, reopen, format and clang-tidy passed. Manual text editor and watcher interaction pending. Only float properties supported.

## capabilities

codex/playable-capabilities. R1 portable fallback. A free query keeps the existing device vtable unchanged. Optional limits distinguish missing measurements from zero. Unsupported requests chose one sample and left optional features disabled. Release builds, 315 native XML, 52 Python, reopen, format and clang-tidy passed.

## vulkan-probe

codex/playable-vulkan-probe. Vulkan reports physical limits, selected families, driver version and VMA allocation bytes. Apple M2 via MoltenVK driver 10400. Material draw probe passed. Both Release builds, 315 native, 52 Python, format and tidy passed including both fixture translation units. No timestamp or ray flags inferred from extensions.

## metal-probe

codex/playable-metal-probe. R1 Metal. Corrected a preprocessor guard and the expected V axis using the GLB apex V=1. XML explicitly includes MetalReferenceTests.PlayableUVAndDepth. Release builds, 316 native cases, 52 Python, format and tidy passed. Ran python3 Scripts/python/MetalReference.py bin/Release-macosx-AARCH64/Tests/Tests test-results/metal-848dabf. See Tests/Benchmarks/PlayableMetal for 1280×720 single-sample fixed projection PNG and 3×600 measured frames after 120 warmup each. Device allocations are snapshots, not process RAM. UV shader with depth-tested receiver, no raster shadow or ray path. Metal texture and binding maxima left unavailable.

## d3d12-bootstrap

codex/playable-d3d12-bootstrap. R2 partial. Windows-only hardware or WARP diagnostic with debug queue, bounded waits, per-buffer allocators and flip presentation. Does not advertise a usable D3D12 editor or replace the unsupported factory. Zig 0.14.1 c++ -target x86_64-windows-gnu -std=c++23 -IMixture/include -isystem vendor/googletest/googletest/include -c on Bootstrap.cpp and D3D12GraphicsTests.cpp succeeded. Windows-target clang-tidy with Zig libc++ and MinGW headers passed. Release builds, 317 native XML including UnsupportedPlatform, 52 Python, reopen, format and macOS tidy passed. Native Windows MSVC link, debug layer, actual readback, resize and live-object evidence pending. R3–R5 gated by platform checks.

## Integration review and current status

The original [audit matrix](2026-12-31-roadmap.md) describes the starting revision. Branch codex/playable-review at 1e7c915 addresses two review findings. ParameterKeysCountAgainstResidentBudget failed before the fix with 404 reported bytes against a minimum of 3476. It now rejects admission below the lower bound and publishes with 64 KiB. TrashRetiresOldPinAndRestorationReadsFreshBytes originally returned the deleted pin after restoration. The application thread now processes watcher deletions, retires the previous allocation and preserves same-ID moves. An existing consumer retains its own pin. Both regressions passed.

| Area | Implementation evidence | Remaining acceptance |
| --- | --- | --- |
| 0, 1 and source backlog | [Baseline audit](2026-12-31-roadmap.md), compiler database c468383 | Windows and Linux builds and XML on this revision |
| 2 A1–A4, B1–B2 | 0d34274 through 5292ec1, 1e7c915. Fresh process, typed references and paired moves | Manual authoring, injected second rename failure, backend coverage |
| Runtime phases 1 and 2 | 2ec5142, e331c24. Multi-queue rejection, Metal and MoltenVK transfer and compute tests | Physical family transfers, complete pixel and memory comparison |
| S1–S3 | 26c5386, cb4790a, 0571fc7. Reversal, explicit fallback and standalone cooked replacements | GPU pressure, cold and warm distributions, partial residency beyond explicit cooked levels |
| 3 Controllers, Sound, Play | 1b4aaa3, 8fdb882, 8b3fc32. Three sessions with offline click and simulated input | Physical controller, focus, unplug, speaker, stop during playback |
| 4 Developer tools | 4fd06c1, 8a15280, e896e35. Shader diagnostics, isolated script execution, repair and scene persistence | Manual editor interactions, debugger and non-macOS validation |
| 5 R1 | 24545db, b2732d5, 848dabf. Metal reference, Vulkan limits | Native discrete GPU reference and raster shadow comparison |
| 5 R2 | b113bf9. Diagnostic source and Windows x64 cross-compile | Native MSVC, debug layer, WARP and hardware. General RHI integration remains open |
| 5 R3–R5 | No implementation claimed | D3D12 rendering and ImGui, ray shadow prototype and per-family ports after prerequisites |
| Docs | [Manual walkthrough](../../../Tests/PLAYABLE.md), capture manifest, runtime decisions | Record any native follow-up against its precise SHA |

### Local gate

Apple M2, macOS 26.5 build 25F71, Xcode 26.0 build 17A5305k, SDK 26.0. The final code batch passed both Release builds, 319 native tests with all 319 XML records completed and 52 Python tests. Normal and recovery watcher smoke and the three-session play run passed. actionlint 1.7.12 passed. All 74 modified first-party C-family files passed clang-format. clang-tidy processed 42 macOS translation units from the compilation database and repeated the modified units after review. The local .clang-tidy configuration remains untracked as found. Windows-specific diagnostic sources also used the MinGW cross target with Zig 0.14.1 libc++ headers. No global check suppressions added.

Commands use the local SDK paths and the GRAPHICS.md fixture setup so a missing shader cannot silently count as a hardware pass.

```sh
export VULKAN_SDK="$HOME/VulkanSDK/1.4.335.0/macOS"
export PATH="/opt/homebrew/opt/llvm/bin:/opt/homebrew/bin:$VULKAN_SDK/bin:$PATH"
export VK_ICD_FILENAMES="$VULKAN_SDK/share/vulkan/icd.d/MoltenVK_icd.json"
export VK_LAYER_PATH="$VULKAN_SDK/share/vulkan/explicit_layer.d"
vendor/premake/bin/premake5 xcode4
vendor/premake/bin/premake5 compdb
python3 -m unittest discover -s Scripts/python/tests -v
actionlint .github/workflows/build.yml
python3 Scripts/python/BuildNative.py Tests
sed -n '/^fixtures=$(mktemp -d)/,/^  python3 Scripts\/python\/RunTests.py/p' Tests/GRAPHICS.md | bash -e
python3 Scripts/python/BuildNative.py Editor
EDITOR=bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor
python3 Scripts/python/SmokePlayable.py --editor "$EDITOR" --scenario play
git diff --name-only de6b7c7 HEAD | grep -E '^(Editor|Mixture|Tests)/.*\.(cpp|hpp|mm|h)$' | xargs clang-format --dry-run --Werror
git diff --name-only de6b7c7 HEAD | grep -E '^(Editor|Mixture|Tests)/.*\.(cpp|mm)$' | grep -v 'Platform/D3D12' | xargs -P 3 -n 4 clang-tidy -p build
```

### Remaining native cells

| Environment | Required checks still open |
| --- | --- |
| ubuntu-24.04, Build on ubuntu-latest | GCC Release Tests XML, Editor build, Vulkan validation on native GPU and discrete transfer family |
| windows-2022, Build on windows-latest | MSVC Release Tests XML, Editor build, native Vulkan, interactive WARP debug and physical D3D12 debug as separate runs |
| macos-15, Build on macos-latest | Hosted Release Tests XML and Editor build. Local Apple M2 results cover one host only |
| Physical input and sound | Gamepad models, focus capture, disconnect and reconnect, real audio output and shutdown |
| Advanced GPU | Per-backend repeated reference, successful D3D12 fixture parity, hardware ray support and forced fallback. No ray capability enabled |

Opening the PR requests quick checks and native tests. Editor builds and hardware checks require separate evidence. No manual CI dispatch or direct master push.

## PR 99 corrections
Windows run 53112585296 failed at Bootstrap.cpp C1020 on 7e3abed. Moved mxpch.hpp outside the conditional. Windows x64 Zig syntax and clang-tidy passed. Local macOS Release repeated the commands above with 319 native and 52 Python passes and Editor built. MSVC rerun pending.

Submodules. Compared both upstream headers with diff -qw and checked git ls-files -s for mode 160000. Repeated macOS verification with 319 native and 52 Python passes and Editor built. No first-party C++ changed.

### C# replacement

codex/playable-csharp removes the previous script dependency, changes editor and serializer inputs to .cs, and builds Managed/ScriptHost.csproj with .NET SDK 10.0.405. See the [contract](../specs/scripting-runtime.md) for full trust, deadlines and synchronous compilation costs. Numeric ID 7 and the native API remain unchanged.

Reproduced three script failures when Xcode exported the native target name to MSBuild. Explicit assembly and target names corrected the output. Repeated the verification prerequisites above after regenerating with `vendor/premake/bin/premake5 xcode4` and `vendor/premake/bin/premake5 compdb`. Ran clang-format -i and --dry-run --Werror on the six changed first-party files and clang-tidy -p build on the five translation units, zero diagnostics. Python 52 passed, actionlint passed, native Release XML 319 passed with zero failures, errors or skips. Editor built and `python3 Scripts/python/SmokePlayable.py --scenario play --editor bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor` passed. The native suite covers validation without execution, failed Create and reload, infinite Update, stale entity and play rollback. The smoke checks the scene separately.

Windows bridge object compilation passed with Zig 0.14.1 using the Vulkan SDK include directory.

```sh
zig c++ -target x86_64-windows-gnu -std=c++23 -IMixture/include -IOpal/include -isystem vendor/glm -isystem vendor/spdlog/include -DOPAL_RELEASE -c -I"$VULKAN_SDK/include" -IMixture/src -Ivendor/flecs/include -Ivendor/glfw/include -Ivendor/imgui Mixture/src/Mixture/Scripting/ScriptRuntime.cpp -o cs.obj
```

[Run 53112585296](https://github.com/BusinessDirt/Mixture/actions/runs/53112585296) passed hosted macOS and Linux on 7e3abed only. All three hosted platforms remain pending for this change, including MSVC and the Windows process transport. No manual dispatch or hardware sign-off.

### Windows capability linker regression

[Build 94](https://github.com/BusinessDirt/Mixture/actions/runs/53150319242) on 35bb711 passed quick checks, Ubuntu and macOS. MSVC 14.44.35207 failed linking Tests with LNK2019 in CapabilitiesTests.obj. The Windows Unicode preprocessor expanded the engine return type to DeviceCapabilitiesW. A synthetic GDI macro before the public header reproduced the missing type before the fix. Preserve the caller macro across the header and remove it locally in the implementation. The regression now checks the return type before including additional platform headers.

Cross-check with Zig 0.14.1 from the repository root, repeating with each source and its own object path.

```sh
for source in Mixture/src/Mixture/Render/RHI/DeviceCapabilities.cpp Tests/src/CapabilitiesTests.cpp; do
  zig c++ -target x86_64-windows-gnu -std=c++23 -IMixture/include -IOpal/include -isystem vendor/glm -isystem vendor/spdlog/include -DOPAL_RELEASE -DUNICODE -D_UNICODE -I"$VULKAN_SDK/include" -Ivendor/flecs/include -Ivendor/glfw/include -Ivendor/imgui -Ivendor/googletest/googletest/include -c "$source" -o "/tmp/$(basename "$source").obj"
done
```

Both objects compiled. Windows preprocessing with -E instead of -c shows DeviceCapabilities consistently. No native Windows link or execution claimed.

Repeated the macOS verification prerequisites above with SDK 10.0.405. Python 52 passed, native Release XML 319 passed with no skips or failures, Editor built. clang-format -i and --dry-run --Werror passed on all three files. clang-tidy -p build passed on both translation units.

### Checkout and managed bindings

[Build 95](https://github.com/BusinessDirt/Mixture/actions/runs/53152374389) on 276d70b ran Windows Build Tests, Run Tests and Upload Test Results. Downloaded artifact 18407343187 reported 284 completed, 15 skipped and zero failures/errors. All three C# tests completed. macOS and Linux were excluded. PR review threads returned zero. A fresh git clone --depth 1 --branch codex/playable-integration --recurse-submodules --shallow-submodules --jobs 5 at 276d70b had 12 matching recursive pins and a clean status. dotnet build Managed -c Release passed there.

codex/playable-script-bindings. BindsPlayerSnapshotBeforeCreateAndRefreshesPosition failed CS0103 before the change. EntityId, Position and Parameter now expose bounded snapshots with no scene pointers. LLVM format and tidy passed on ScriptRuntime.cpp and ScriptTests.cpp. Zig x64 Windows object compilation passed for ScriptRuntime.cpp. Repeated macOS prerequisites with .NET 10.0.405, 320 native cases, 52 Python tests, zero failures or skips, Editor built. Updated native runners pending.

### Script inspector and shared fixture

codex/playable-script-inspector. The Inspector edits a component copy. Speed changes previously missed the change flag and could disappear. The editor now signals accepted edits, supports adding, changing and removing named float values, and rejects nonfinite values, oversized names and overflow beyond 32 fields. Empty registered sources can insert a player template. The shared Player.cs fixture uses GUID 104 and consumes boost. TrustedReloadKeepsAuthoringState checks persisted parameters and movement across failed and repaired reloads. InspectorReportsScriptEditsAndHonorsSceneLimits checks the change signal, bounds and compilation of the template.

Repeated the local macOS commands above. clang-format -i and --dry-run --Werror on five C++ files and clang-tidy -p build on three translation units passed. Release XML 321 passed with no skips or failures. Python 52 passed, Editor built, SmokePlayable.py --scenario play passed. Manual Inspector input, physical gamepad/audio and hosted validation of these changes remain open.

### Async C# compilation

codex/playable-async-scripts. PendingReloadKeepsPlayerAndRejectsStaleGeneration failed to compile before PollReload existed. Preparation now stops before assembly loading, with one pending job per player. The application thread compares revisions, rejects stale generations and binds the latest transform before Create. The existing synchronous API waits for the same path. Play polls each tick. Editor validation uses an owned source copy, suppresses superseded saves and joins on detach. Activation and teardown can still block. Manual editor interaction pending.

Repeated local macOS prerequisites including clang-format -i and --dry-run --Werror on seven files, clang-tidy -p build on four changed translation units and Zig Windows x64 compilation of ScriptRuntime.cpp. Release XML 322 passed with no skips or failures, Python 52 passed, Editor built and SmokePlayable.py --scenario play passed. Hosted runners pending.

### DXIL stages

codex/playable-dxil-stages. ReflectsIndexedDrawStages initially had no per-stage API. Slang now emits distinct vertex and fragment DXIL for a single module, reflects tint at b2 and rejects a missing stage. Existing whole-program entry points retained. Repeated macOS prerequisites with 323 native and 52 Python passes, Editor built. clang-format and clang-tidy passed. Zig x64 Windows objects compiled for ShaderCompiler.cpp and D3D12GraphicsTests.cpp. This validates shader generation only.

### D3D12 indexed diagnostic

codex/playable-d3d12-indexed. Windows fixture failed compilation before SetMesh and PresentMesh existed. Immutable vertex and index upload, reflected tint constants, PSO replacement, per-slot retention and center readback extend the diagnostic. Both Windows objects and Windows-targeted clang-tidy passed with the Zig headers. clang-format passed. First macOS run timed out in the C# snapshot test after 225 seconds. Five isolated repetitions passed and the full rerun passed 323 native and 52 Python tests with Editor built. Cause of that timeout remains unconfirmed. Windows graphics execution, ImGui and general RHI integration remain open.

### Metal directional shadows

codex/playable-metal-shadows. DirectionalShadowFallbackAndMotion failed before the prototype existed. The Metal mask now caches a triangle acceleration structure, rebuilds a translated instance structure and falls back to indexed rasterization when disabled or unsupported. A separate opt-in prototype keeps general editor capabilities unchanged. Three validation trials and pixel comparison results are in Tests/GRAPHICS.md. Repeated Premake xcode4 and compdb generation, clang-format and clang-tidy on changed files, 324 native passes with zero skips, 52 Python passes and Release Editor built. No other device claimed.

### Vulkan visibility reference

codex/playable-portable-shadows. PortableShadowTests.VulkanComputeMatchesMovingMask failed before DirectionalShadow existed. Vulkan compute now tests directional rays against up to 64 triangles using ordinary storage buffers. Transfer, compute and readback declare graph resources explicitly. Compared 1280×720 masks with Metal raster output at offsets 0, 0.65 and 0 using MoltenVK on M2. Zero differing pixels and no validation errors. This synchronous reference uses no Vulkan hardware ray query extensions and is outside the editor frame loop. Additional devices pending.

Regenerated Xcode and compile commands. Repeated formatting and tidy, fixed the return initializer diagnostic, cross-compiled both Windows objects, reran macOS Release XML 325 passed, zero failures or skips, 52 Python passed, Editor built.
