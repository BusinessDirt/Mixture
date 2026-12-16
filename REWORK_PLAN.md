# Mixture rework plan

Temporary planning document based on master at `c9c45e1`. Each numbered item is a proposed PR with a separate acceptance check. Replace completed items with links to their PRs. Move lasting decisions into the relevant module docs and remove this file and the workflow comment when the list is empty.

## Integration checkpoint on December 16, 2026

The integration branch is `codex/rework-integration`. Each work item has a
`codex/rework/<lowercase-id>` branch. Branches include earlier integrated
work, so review the individual merge diffs. The plan below records the
original scope and acceptance checks. A branch with code does not imply
all of its checks passed.

| Work | Evidence and remaining checks |
| --- | --- |
| CI-1 through CI-4 | Manual fast, Tests and full scopes. See [check names and activation gates](.github/BUILD.md). Automatic triggers remain paused. No ruleset changes. |
| PERF-1, PERF-2 | [Editor measurements](Tests/GRAPHICS.md) and [watcher shutdown](Tests/Benchmarks/watcher-shutdown.md). Measurements are local to an M2. First draw includes shader readiness. Isolated asset latency still needs a dedicated measurement. |
| GPU-1, GPU-2, M-1 through M-5 | [Graphics matrix](Tests/GRAPHICS.md). Metal device tests, windowed smoke, shader failure and recovery, live texture preview, resize and frame capture exercised locally. Vulkan hardware parity, presented-image comparison and broader device coverage remain open. |
| R-1 through R-5 | Scene extraction and material snapshots live in the engine. A structural cache reuses pass ordering, barriers, lifetimes and release lists. Imports and callbacks remain frame-local. Frame slots retain shader, pipeline and uniform references. See [alternating measurements](Tests/Benchmarks/metal-m2-alternating.json). |
| ASSET-1 through ASSET-4 | Shared root and sidecar resolution, cancellable executor, bounded candidate queue, frame-boundary commits and dependent shader pipeline validation. The smoke layer exercises texture upload and replacement. File-backed material dependency tracking and a general material texture binding path remain open. |
| CORE-1, CORE-2, EDITOR-1 | Application-owned statistics, [thread ownership](Mixture/THREADING.md), event removal tests, injected editor context, UUID selection and viewport ownership. Scene replacement and deleted selection have tests. The stress check closes the viewport, verifies swapchain fallback and reopens it. |

Local Release verification on Apple M2 passed 137 native tests, including
12 Metal tests. Both UI and UI-disabled stress checks passed. The trace and
validation logs live under ignored `test-results/metal/`. The latest setup
suite passed 34 tests and actionlint passed. See the [hosted runs](.github/BUILD.md)
for revision-specific results. These are separate runs, not a single
green matrix on the integration head.

## Original rollout sequence

1. Merge the manual-only workflow change. Check whether branch rules require the old matrix jobs before merging. A required check that never runs can block a PR. Existing runs need separate cancellation if still active.
2. Start CI-1, PERF-1, GPU-1, ASSET-1 and CORE-1 independently. Prioritize a fast check and a reproducible Metal failure before changing public APIs.
3. Follow the dependencies below. Keep the editor runnable at every merge. Add adapters for existing callers, migrate one consumer at a time and remove each adapter once the last caller moves. Preserve asset IDs, existing files and Vulkan behavior throughout.

While automatic checks are paused, attach local results and any skipped platforms to each PR. Run `python3 -m unittest discover -s Scripts/python/tests -v` for setup changes. For engine changes build the Release Tests target and run `python3 Scripts/python/RunTests.py --configuration Release --output test-results/results.xml`. For graphics changes also build the editor and record the backend, GPU, validation output and smoke-test result. A compile alone cannot verify presentation.

## CI and build tooling

The only workflow is [Build](.github/workflows/build.yml). [Run 49817370050](https://github.com/BusinessDirt/Mixture/actions/runs/49817370050) shows both [Windows](https://github.com/BusinessDirt/Mixture/actions/runs/49817370050/job/153490143942) and [macOS](https://github.com/BusinessDirt/Mixture/actions/runs/49817370050/job/153490144100) failing to download Vulkan SDK 1.3.296.0. The original Ubuntu label read `ubuntu-late1st`. The original matrix repeated Python tests after SDK setup and requested a system upgrade on Linux. The pause leaves manual dispatch available for diagnosis. The integration branch has the SDK, runner and setup repairs.

| PR | Depends on | Change and acceptance check |
| --- | --- | --- |
| CI-1 | None | Split Python setup tests and workflow lint into a single lightweight manual job with no SDK or recursive checkout. Add per-branch cancellation for superseded runs and a finite timeout. Prove a broken Python test fails this job and record cold duration. |
| CI-2 | None | Correct the runner label, replace the OS upgrade with targeted noninteractive package installation and skip empty steps. Test SDK availability on each platform, pin a verified version in one place and align setup scripts. Check Premake and Slang dependencies before removing Vulkan from any macOS build. Generate projects and compile Tests from a clean checkout on all three runners. |
| CI-3 | CI-2 | Build only the targets needed for each check. Separate Tests from full editor builds. Cache SDK and compiler inputs by OS, architecture, toolchain and dependency revisions. Compare cold and warm runs, change a dependency to prove invalidation and verify test XML is published on test failure. |
| CI-4 | CI-1, CI-3 | Restore automatic PR checks against master for the fast job and one reliable native Tests build. Run the full platform matrix on demand and on a schedule. Align required check names with branch rules. Verify a failing PR blocks merge and a superseding commit cancels old work. |

**Reactivation gate.** Require two consecutive successful manual runs of the proposed PR jobs, including a cold run, plus an intentional failure that reports the right step. Proposed warm targets are under two minutes for the fast job and ten for native Tests. Publish measured times and adjust the targets if necessary. Keep hardware-dependent graphics tests separate from hosted compile checks.

## Measurement and backend parity

- **PERF-1 · Independent.** Add a repeatable scene and asset workload using `RenderStats` and the editor stats panel. Record hardware, build, scene size, cold startup, warm frame CPU and GPU times, graph compilation, allocations, peak resident memory and asset latency. Use three runs with fixed input and report median and p95 after warmup. Mark unavailable GPU counters explicitly. Save a baseline before optimizing.
- **GPU-1 · Independent.** Build a small RHI test fixture outside the editor. Inventory the operations in `IGraphicsContext`, `IGraphicsDevice` and `ICommandList` against both backends. Record supported, unsupported and untested cases. Start with a clear, indexed textured draw, depth and two passes sampling an intermediate target. Compare known pixels with a documented tolerance on each backend. Record unavailable hardware as skipped.
- **GPU-2 · After GPU-1.** Turn unsupported combinations into explicit capability results or creation errors. Cover invalid descriptors, unsupported formats and failed shader or pipeline creation. Verify neither backend caches unusable objects and callers receive the failing descriptor and reason.

## Metal completion

The editor already selects Metal and the engine has a swapchain, command list, resources, pipeline and ImGui backend. The following items distinguish visible implementation gaps from behavior that needs a hardware test. Each starts from GPU-1 and can proceed independently.

| PR | Evidence and scope | Acceptance check |
| --- | --- | --- |
| M-1 | In `Platform/Metal/Command/CommandList.cpp` both draw paths hard-code triangles. Map the pipeline topology for both and document the current 32-bit index contract. | Draw triangle lists, strips, lines and points with indexed and non-indexed variants. Verify first-index and vertex offsets. |
| M-2 | `SetTexture` and `SetUniformBuffer` fall back to set or binding, and push constants fall back to slot 30. Trace Slang reflection through pipeline creation and resolve slots per stage and resource kind. | Use two sets sharing a binding number, multiple bindings in one set and distinct vertex and fragment constants. Verify output and diagnostics for missing mappings. |
| M-3 | `CommandList::End` commits separately from drawable presentation in `Swapchain.mm`. `Context::EndFrame` rotates two frame slots. Connect presentation to the rendering submission and gate reuse on GPU completion. | Stress resize, minimize, missing drawables, slow GPU completion and shutdown with frames in flight. Verify no stale frames, leaks or validation errors. |
| M-4 | Both Metal barrier overrides are empty. Document which transitions tracked resources and encoder boundaries already cover. Implement synchronization only for hazards left uncovered. Check texture upload stride, byte bounds and ownership of borrowed drawable textures. | Test upload-to-sample, render-to-sample, depth reuse and invalid upload sizes with Metal validation enabled. Compare expected pixels. |

**M-5 · After M-1 through M-4.** Run the editor with `Assets/Shader/Default.slang`, the scene viewport and ImGui together. Reload a shader and texture, resize repeatedly and close cleanly. Save validation logs and a frame capture. Resolve every GPU-1 row required by the editor or document a tested fallback before declaring parity.

## Rendering and scene extraction

| PR | Depends on | Change and acceptance check |
| --- | --- | --- |
| R-1 | None | Extract the GBuffer pass from `Editor/src/MainLayer.cpp` into an engine scene renderer. Pass immutable camera, viewport and draw data from the scene. Keep panel and selection state in the editor. Render the same scene without editor panels and test disabled and deleted entities. |
| R-2 | None | Separate planning from execution in `RenderGraph.cpp`. Produce an inspectable ordered pass list with resource lifetimes and transitions. Extend `RenderGraphTests.cpp` for cycles, independent passes, imported resources and read/write hazards without a GPU. |
| R-3 | R-2, PERF-1 | Measure per-frame compilation in `Application.cpp`. Reuse plans only when topology, resource descriptors and dependencies match. Keep callbacks and imported handles frame-local. Verify resize and pass changes invalidate reuse and compare p95 compile time and memory to baseline. |
| R-4 | GPU-1, M-3 | Give the resource cache a backend-neutral completion signal for transient reuse and deferred destruction. Test delayed completion with a fake device and run both backends under resize stress. Verify bounded memory and no reuse before completion. |
| R-5 | R-1, PERF-1 | Separate material parameters from per-frame GPU buffers. Batch compatible opaque draws and preserve transparent order. Compare draw counts, CPU time and reference images for repeated and distinct materials. Keep batching only if measurements justify it. |

## Assets and hot reload

- **ASSET-1 · Independent.** Separate path resolution, registry identity and metadata persistence from `AssetManager`. Use a temporary asset root in `AssetTests.cpp`. Verify stable UUIDs across restart, rename, duplicate paths and malformed metadata. Preserve existing sidecars.
- **ASSET-2 · Independent.** Isolate the existing worker queue behind an injectable executor. Define completion, cancellation and shutdown for each request. Test duplicate loads, cancellation during decode, retry after failure and shutdown under load using controlled scheduling. Every accepted request must reach one terminal state.
- **ASSET-3 · After ASSET-1 and ASSET-2.** Split CPU decoding from device uploads and publish versioned results. Bound pending upload bytes and track cache residency separately from in-flight data. Test eviction with live handles, a slow uploader and an older completion arriving after a reload.
- **ASSET-4 · After ASSET-3 and GPU-2.** Route file changes through explicit shader, material and pipeline dependencies. Coalesce repeated events and swap successful generations at a frame boundary. Break a shader, confirm the prior pipeline still renders, then fix it and verify only affected consumers refresh. Retire old GPU objects through R-4 once available.

## Application, editor and shared systems

- **CORE-1 · Independent.** Document startup and reverse shutdown order in `Application.cpp`. Introduce application-owned service references at the composition point and migrate one global lookup per PR, starting with stats. Test partial initialization failure and two start/stop cycles in one process. Coordinate asset ownership with ASSET-1 before replacing its singleton.
- **CORE-2 · After CORE-1.** Define which thread owns window events, watcher callbacks, scene mutations and GPU submission. Drain queued work before destroying its consumers. Extend event and threading tests for unsubscribe during dispatch, layer removal and shutdown while callbacks are pending.
- **EDITOR-1 · After R-1.** Give panels explicit scene, selection and viewport inputs. Keep rendering and asset loading outside panel code. Test scene replacement, a deleted selection, a closed viewport and reopening the editor without stale references.
- **PERF-2 · After PERF-1, repeated per subsystem.** Profile before changing allocators, task scheduling or cache policy. Select one measured bottleneck per PR, reproduce it in a benchmark and compare the same workload before and after. Revert speculative complexity if the gain falls within run-to-run variance or other workloads regress.

Keep cross-cutting interface changes in small prerequisite PRs. When two items touch the same owner, land the interface and its compatibility tests first, then migrate the consumers separately. Record any newly discovered dependency here so unrelated work can continue.
