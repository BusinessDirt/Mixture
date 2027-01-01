# Graphics checks

Run the Release Tests executable with `--gtest_filter=*Metal*Tests*.*` on macOS with a Metal device. Use `MTL_DEBUG_LAYER=1` to enable API validation. Run the entire suite as well to cover CPU-side policies. A skipped device test gives no hardware result.

The offscreen fixture uses the engine device and command list without a window. Indexed cases clear RGBA8 to green in a first pass. Non-indexed cases upload one green pixel on a black background. The draw reads that texture into a black target through indexed and non-indexed point, line, triangle and strip draws with a D32 attachment. Indexed draws use nonzero index and base vertex offsets. Readback after command completion must equal (0, 255, 0, 255) on covered samples and (0, 0, 0, 255) elsewhere. This tests single-queue render-to-sample ordering. It does not exercise a drawable or prove correct depth rejection.

## Coverage by interface

| Operation | Metal | Vulkan |
| --- | --- | --- |
| Device creation, buffer, texture, shader, pipeline | Offscreen test with native MSL | CPU upload, shader input and pipeline policy tests |
| Command recording, render pass, indexed draw and texture binding | Offscreen pixel check | Hardware check pending |
| Barriers | Implicit tracked-resource ordering in one command buffer | Resource state mapping unit tests |
| Vertex and uniform binding, push constants, scissor and viewport | Editor smoke test required | Editor smoke test required |
| Context acquisition, resize, frame reuse, presentation and idle wait | Hidden GLFW window with resize and slot reuse, missing drawable and queue idle | Windowed test required |

For Vulkan parity, use the same two passes and pixel expectation on a Vulkan-capable runner with validation enabled. The masked draw below exercises Vulkan readback separately. Keep device initialization failures distinct from unavailable hardware.

## Editor smoke test

From the repository root, run `python3 Scripts/python/SmokeEditor.py bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor` after building the Release editor. The script starts a windowed session, modifies a temporary copy of Default.slang and checks for a watcher event, a second shader load, a scene draw late in the session and a clean exit. It enables Metal validation on macOS. The editor must have access to a window server. Hardware frame captures and texture-file reloads are separate checks.

## RHI workloads

Run `python3 Scripts/python/BenchmarkEditor.py bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor --rhi` with validation disabled for measurements. Use the equivalent Release executable on Vulkan. The [Metal M2 baseline](Benchmarks/metal-m2-rhi.json) uses the default 1280 × 720 window with UI disabled. Each of three rounds starts a fresh editor process per scene, skips the first 120 submitted scene frames and samples 600 more. The script rejects unexpected draw or pass counts.

| Scene | Passes | Draws per pass | Targets |
| --- | ---: | ---: | --- |
| small | 1 | 1 | Default cube and backbuffer |
| single-pass | 1 | 4096 | Repeated scaled cube on the backbuffer |
| many-pass | 64 | 64 | Same scaled cube on the backbuffer and 63 independent offscreen targets at one eighth width and height |

Run `BenchmarkEditor.py <editor> --rhi --parallel-recording` to opt into
worker recording. The script verifies 64 worker-recorded passes in every
many-pass sample and serial fallback for each one-pass workload. Metal GPU
timing spans the first and last ordered frame buffers. The hardware material
fixture reads back worker-rendered pixels across reuse of a frame slot.

Compare each workload against itself on the same hardware. The many-pass workload uses more attachment bandwidth. Recording includes command-list acquisition, resource realization, graph execution and command-list end. Submission covers Vulkan queue setup and submission or Metal commit, excluding explicit presentation calls. Frame wait measures CPU time waiting for the frame slot before drawable acquisition. GPU samples are the most recently completed frame-slot timings and may lag CPU samples. If any timing is unavailable the GPU distribution is null.

Descriptor allocations count successful command-list descriptor sets, barriers count explicit native command-list barrier calls, and staging bytes count upload payloads staged on the application thread since the previous submission. Native Metal bindings, implicit hazards and direct mapped writes do not increase those counters.

### Recording comparison on Apple M2

Serial recording remains the default. On macOS, add `--vulkan` to either
`--rhi` command to use MoltenVK. The [36 Release sessions](Benchmarks/m2-rhi-recording.json)
used the same Apple M2, 1280 × 720, 120 warm-up frames and 600 samples as
the [initial Metal benchmark](Benchmarks/metal-m2-rhi.json). Each number
is the median of three session medians or three session p95s, in milliseconds.
The opt-in mode still records one-pass workloads on the application thread.
The initial benchmark did not measure Vulkan or native state calls.

| Backend | Workload | Initial recording | Serial recording | Opt-in recording | Serial render CPU | Opt-in render CPU |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Metal | Small | 0.123 / 0.172 | 0.126 / 0.157 | 0.125 / 0.160 | 0.537 | 0.535 |
| Metal | Single pass | 1.663 / 1.780 | 1.801 / 1.936 | 1.793 / 1.930 | 3.663 | 3.664 |
| Metal | Many passes | 0.952 / 1.094 | 1.819 / 2.031 | 0.777 / 1.352 | 6.513 | 5.955 |
| MoltenVK | Small | — | 0.048 / 0.065 | 0.047 / 0.066 | 16.329 | 16.365 |
| MoltenVK | Single pass | — | 0.936 / 1.313 | 1.139 / 1.313 | 16.025 | 16.009 |
| MoltenVK | Many passes | — | 0.610 / 0.638 | 0.355 / 0.470 | 16.483 | 16.546 |

Recording columns show median / p95. Render CPU columns show medians.
With workers, many-pass recording fell in all three sessions on both APIs.
Metal many-pass GPU time rose from 4.717 to 5.295 ms. Metal serial single-pass
recording was about 8% slower than the initial build. MoltenVK submission
dominated total render CPU time, with no net many-pass CPU improvement.
Vulkan GPU timestamps were unavailable. The two one-pass MoltenVK session
groups varied even with no worker passes. These measurements cover the full
rework and do not isolate virtual dispatch or the state cache.

`native_state_calls` counts graphics pipeline and descriptor binds, buffer
and texture setters, sampler state, rasterizer and depth settings, viewport
and scissor. It excludes push constants, resource residency declarations,
shader table construction and raw native UI commands. Both modes emitted
14 calls per pass on Metal and 7 on Vulkan at the median, independent of
draw count. Native APIs group operations differently. To interleave native
UI and RHI draws, call `InvalidateGraphicsState()` at the boundary and
rebind all state before the next RHI draw.

## Release editor benchmark

Run `python3 Scripts/python/BenchmarkEditor.py bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor`. The [M2 baseline](Benchmarks/metal-m2-release.json) uses the default 1280 × 720 editor, one cube, default lights, UI and Metal. Each of three fresh processes loads a disposable asset tree, waits for the first scene draw, skips 120 frames and measures 600. System file caches are left warm.

Startup measures static initialization through the first update. First draw measures the additional wait for scene and shader readiness. CPU rendering covers graph construction through submission after drawable acquisition. GPU time comes from completed Metal submissions and is null when unavailable. Transient allocations count graph cache misses that created resources. Peak RAM is the maximum sampled process resident memory. Frame time includes presentation pacing. Compare the same machine and workload without competing builds.

For a failed-then-repaired shader edit, pass `--recovery` to
`Scripts/python/SmokeEditor.py`. Add `--no-ui` to exercise the scene without
ImGui. The script edits only disposable assets and checks for scene draws
before and after the expected compiler error and after generation 2 commits.
The pipeline cache test separately rejects a failed device pipeline and checks
that an unrelated shader's pipeline stays cached.

Use `--compare-plans` with BenchmarkEditor.py to alternate reuse off and on
in the same executable. [Separate builds](Benchmarks/metal-m2-graph.json)
showed higher overall CPU times after the change. The [controlled repeat](Benchmarks/metal-m2-alternating.json)
on M2 showed median CPU rendering of 3.120 ms compiled and 3.119 ms reused.
The median of the three compile p95s fell from 6.96 to 1.58 microseconds.
Median peak sampled RAM went from 177.3 to 177.7 MB. Frame times stayed
near 16.6 ms. These measurements support a compiler improvement only.
Set `MIXTURE_DISABLE_PLAN_REUSE=1` to diagnose a rendering difference.

## Metal frame and live texture check

After building Release, create an output directory and choose a new trace path.

```sh
mkdir -p test-results/metal
python3 Scripts/python/SmokeEditor.py bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor --stress --capture test-results/metal/frame.gputrace
```

Open the trace in Xcode. The opt-in capture records a frame after startup.
The stress layer uploads a disposable 1×1 TGA to a preview, changes it from
green to red through the watcher and waits for six framebuffer resize events.
This checks decoded values, device upload and preview registration. It does
not compare pixels on the presented surface. Use a separate run with
`--stress --recovery` to combine resize and texture replacement with the
intentional shader compilation error.

Both runs completed on Apple M2 with API validation on 2026-12-16. The
capture run emitted no engine errors. The recovery run reported the expected
shader error and continued rendering. Traces and raw logs stay local because
they can contain machine paths and shader contents.

Use `--compare-materials` with BenchmarkEditor.py to add a grid of 256
cubes to the default scene. The shared case uses one material, the distinct
case varies roughness per cube. The [M2 runs](Benchmarks/metal-m2-materials.json)
alternated forced rebinding and skipping adjacent duplicate bindings.
Both cases kept 265 reported draws including UI. Shared median GPU time
fell from 0.679 to 0.671 ms across the three runs per mode. Distinct medians
were 0.679 and 0.677 ms. CPU timings varied more than the shared-case
difference. Keep the small redundant binding check, retain order and avoid
drawing multiple objects in a single instance batch without further evidence.
No pixel equivalence measurement was made.

With UI enabled, `--stress` also closes and reopens the viewport. The smoke
layer checks that the backbuffer alias switches to the swapchain while
closed and returns to a valid offscreen viewport after reopening.

## Phase 1 attachment and upload checks

The MetalGraphicsTestsAdvanced and VulkanGraphicsTests shared fixture draws a fullscreen triangle from separate
position and color streams. A scissored black draw writes stencil 1 on the left.
A green draw tests equality over the whole target. All 16 pixels must match the
green left half and opaque black right half at 1× and the best common count up to 4×.
The multisampled pass resolves to a single-sample color texture.

Build the standalone upload benchmark on macOS with the Vulkan SDK configured.

```sh
clang++ -std=c++23 -O3 -DNDEBUG -IMixture/include -isystem "$VULKAN_SDK/include" Tests/Benchmarks/VulkanUploads.cpp -L"$VULKAN_SDK/lib" -Wl,-rpath,"$VULKAN_SDK/lib" -lvulkan -o /tmp/mix-upload
/tmp/mix-upload
```

Apple M2, MoltenVK, Vulkan SDK 1.4.335.0. Each trial warms up 50 times and
averages 500 submissions of 64 KiB with a verified readback. The staged path
adds a device-local copy and transfer barrier. Both paths reuse allocations and
commands. Times below are microseconds in execution order.

| Path | CPU write through submit | Host fence wait | GPU timestamp interval |
| --- | ---: | ---: | ---: |
| Mapped | 20.49 | 250.09 | 47.04 |
| Staged | 25.76 | 349.39 | 77.44 |
| Staged | 25.75 | 298.26 | 61.84 |
| Mapped | 22.56 | 200.20 | 37.77 |
| Mapped | 24.04 | 214.23 | 41.54 |
| Staged | 23.50 | 267.44 | 61.31 |

The fence serializes each trial iteration to avoid overwriting data in flight.
Its duration includes scheduling and completion overhead. GPU timestamps include
the common readback copy. These results isolate transfer costs and do not predict
editor frame times, allocation overhead or discrete GPU behavior.

### Vulkan masked draw and compute copy chain

With a window server, Vulkan SDK and Vulkan 1.3 device, compile the fixture
shaders and variants and point the Release tests at them. An unset shader directory skips
both opt-in Vulkan hardware tests. A supplied directory with unusable shaders fails.
The Vulkan test creates a hidden GLFW surface and checks the offscreen pixels
after queue completion and host invalidation. The same fixture runs on Metal
with native MSL. This check is separate from the render-to-sample matrix above.

ComputeCopyChain copies a 32-bit value of 41, increments it in a compute shader,
then reads 42 back through a graphics queue copy. The Vulkan fixture records
physical queue indices in the XML. It repeats on a collapsed graphics queue
when the selected families differ and graphics supports compute. Metal uses
one ordered queue. A shared-family run alone does not verify ownership transfer.

```sh
fixtures=$(mktemp -d)
glslc Tests/Shaders/Streams.vert -o "$fixtures/vert.spv"
glslc Tests/Shaders/Streams.frag -o "$fixtures/frag.spv"
glslc Tests/Shaders/Increment.comp -o "$fixtures/comp.spv"
glslc -DNON_UNIT Tests/Shaders/Increment.comp -o "$fixtures/nonunit.spv"
glslc -DSPECIALIZED Tests/Shaders/Increment.comp -o "$fixtures/specialized.spv"
VK_LAYER_VALIDATE_SYNC=1 \
MIXTURE_VULKAN_TEST_SHADERS="$fixtures" VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation MTL_DEBUG_LAYER=1 \
  python3 Scripts/python/RunTests.py --configuration Release --output test-results/results.xml
```

## Bounded albedo textures

The Metal and Vulkan `SeparateStreamsStencilAndResolve` fixtures also compile
`Assets/Shader/Default.slang` and compare 4×4 readback in conventional mode
and, when supported, indexed mode. The first column samples green at index 1.
The second samples red at index 0 of the same page. The remaining columns
sample index 1 of a replacement page, which is red. The shader's ambient term
produces 20 in the selected RGB channel and alpha stays 255. The XML property
`MaterialIndexing` distinguishes tested hardware from fallback-only devices.
The editor smoke test supplies a white page so shader replacement exercises
the material pipeline without tinting the scene.

`MaterialTable::Publish` accepts immutable graphics-ready sampled color textures.
Pin the returned handle and pass the snapshot to `Material::SetAlbedoMaps`.
A snapshot retains its whole page. Use `Select` for a different zero-based
index without reallocating that page, and republish the pin after replacement.
The scene passes the index through the conventional material uniform.
Its current position/normal stream uses world XY and material tiling for albedo.
Texture file paths are not loaded automatically by this API.

The indexed variant has four texture/sampler pairs in logical set 3. Vulkan
uses dynamically uniform sampled-image array indexing and Metal uses a tier 2
argument buffer. Vulkan samplers belong to each texture and the Metal sampler
belongs to the retained pipeline. Both use linear repeat sampling. Larger
pages, entries beyond the table budget and unsupported devices bind the selected
image and sampler directly. Untextured materials keep the original shader.

## Versioned graph checks

During setup, use `WriteVersion` and `ReadVersion` within one graph recording.
Ranges are buffer bytes or texture mip levels. Current native texture views
expose mip zero only. An exact read must fit its producer's write. A legacy
whole-resource read consumes every contributing range. Use `WriteNewVersion`
for separate texture storage when both versions must survive a live overwrite.

Run the Release `RenderGraphTests.*` cases for producer validation, attachment
loads, roots, conflicting versions, partial overwrites and cache invalidation.
`SubmissionPlan::AdjacencyAllocations` counts growth of the flat predecessor
array during compilation. Cache hits preserve the original count. Native
barriers still cover the full allocation.

### Immutable graph variants

Run the Release cases `AlternatingAB`, `HashCollision`, `Resize`, `Rebind`
and `EvictedPlanStaysPinnedUntilInstanceRelease` with plan reuse enabled.
The owner thread declares scene views and dynamic passes before one compile.
Each graph retains eight recent layouts. Instances pin their layout through
recording. Frame callbacks, clear values, resource pins and import readiness
must be supplied again after Clear. Advance the capability epoch on a device
capability change within a graph.

Read `RenderGraph::Timings()` after Compile. Declaration measures wall time
from the first resource or pass to compilation, including intervening UI work.
Key generation includes hashing. Lookup, compilation and instantiation are
separate, with zero compilation time on hits. Compare cold and warm samples
separately and use `MIXTURE_DISABLE_PLAN_REUSE=1` for a cold reference.

### Opt-in transient color image placement

`RenderGraph::SetTransientReuse(true)` lets the Vulkan graphics recording path
place distinct images in one VMA allocation per compatible region in a
completed frame slot. Each image has `VK_IMAGE_CREATE_ALIAS_BIT`. The backend
checks format support, intersects memory types and satisfies the largest size
and alignment before binding all images at the same offset. Dedicated-only
requirements and unsupported placements fall back to ordinary pooled images.
Recording pins keep the entire region alive.

An activation memory barrier makes prior color writes available before
transitioning the next image from undefined and clearing it in full. The first
use must be a full clear with no companion attachments. Every use must be a
color attachment on the same physical queue. Only single-sample images with
identical dimensions, format and usage qualify. Native placement accepts
color attachment usage with optional transfer source. Exports, readbacks,
presentation, imports, pinned entries and multi-queue submissions retain their
existing storage rules. Metal stays pooled pending explicit heap synchronization.
Placement defaults to off.

Run the Vulkan shader fixture above with synchronization validation enabled. In
`VulkanGraphicsTests.SeparateStreamsStencilAndResolve` compare the two
4×4 clear passes with placement disabled and enabled. Verify distinct image
handles and all green pixels in both modes. XML properties report the live
allocation byte increase at peak occupancy, allocator-wide backing block bytes
before and after realization, and Vulkan pipeline barrier calls emitted during
graph recording. Block growth depends on existing free space and ordering.
The extra activation call precedes the second layout transition.
`VulkanGraphicsTests.PlacedImagesRetireAsOneRegion` checks pinning and slot
isolation. The Metal `MetalFrameTests.Unsupported` case requires distinct
images and identical green pixels with either setting.

### Windows indexed draw diagnostic

Install Graphics Tools and use an interactive Windows desktop. Set `MIXTURE_D3D12_TEST=warp` or `hardware` and run the Release Tests executable from the repository root with `--gtest_filter=D3D12GraphicsTests.*`. BootstrapResize checks the imported GLB center pixel, pipeline replacement with a frame in flight, invalid replacement, minimize and resize, and debug errors. Record the adapter and XML separately for each mode. Unset the variable after the check.

### Directional shadow prototype

Run from the checkout with the Release binary and a Metal device.

```sh
for n in 1 2 3; do
  MTL_DEBUG_LAYER=1 bin/Release-macosx-AARCH64/Tests/Tests --gtest_filter=MetalReferenceTests.DirectionalShadowFallbackAndMotion --gtest_output=xml:/tmp/mask$n.xml
done
```

The prototype uses a 1280×720 orthographic receiver at z=1 with the playable GLB at z=0. Raster coverage and any-hit visibility must agree at every pixel before and after translating the instance. Offscreen submission waits for completion. Each trial discards four warmups then reports the upper median of 20 GPU command durations with alternating translations. The timing excludes CPU readback and initial pipeline and triangle structure creation. The ray path rebuilds its instance structure per submission.

| Apple M2, macOS 26.5, Release | Trial 1 ms | Trial 2 ms | Trial 3 ms | Path resource bytes |
| --- | ---: | ---: | ---: | ---: |
| Raster | 0.087500 | 0.086875 | 0.087625 | 983088 |
| Metal ray tracing | 1.095375 | 1.097500 | 1.096125 | 993136 |

Bytes sum the allocated sizes of geometry, mask and applicable acceleration, instance and scratch resources. They exclude pipeline state and driver overhead. The mask retains ray resources when toggled back to raster. This measures a single triangle, not a scene-wide performance estimate.
