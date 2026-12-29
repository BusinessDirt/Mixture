# Mixture RHI design

Draft for approval · 29 December 2026 · baseline 625173f

## Intent and audit

Scale CPU recording for draw-heavy scenes while preserving output, deterministic ordering and safe GPU lifetimes on Vulkan and Metal. Keep DX12 feasible. A DX12 implementation, dedicated render thread, automatic queue scheduling and performance guarantees are out of scope.

| Current path | Design consequence |
| --- | --- |
| Editor MainLayer extracts a SceneView and adds a scene pass. RenderGraph::Execute invokes callbacks serially on one list. | Parallel passes alone cannot speed up one dominant scene pass. Measure that case separately. |
| Vulkan Context::BeginFrame waits on a slot fence, runs transfer cleanup and resets descriptor pools. Buffer uploads can allocate staging storage per upload. | Reclaim storage by actual last use and measure allocation pressure. |
| Vulkan Context::EndFrame submits transfer and compute independently, waits at fixed graphics stages and presents. | A transfer feeding compute needs a dependency before compute runs. A graphics wait alone cannot supply it. |
| The graph emits individual transitions. Metal CommandList barrier overrides are empty. | Define observable ordering and visibility across backends. Empty overrides alone do not establish a bug. |
| Vulkan FlushDescriptors rebuilds sets after dirty bindings. Metal ImGui accesses native command lists. | Measure descriptor churn and isolate native interop. Virtual dispatch is an unproven bottleneck. |

## Approaches

The selected design combines parallel pass recording with application-thread submission. Serial recording remains useful for small workloads. A dedicated render thread adds frame ownership and latency costs. Hybrid binding retains conventional hardware support at the cost of two shader paths. Per-queue timelines express dependencies beyond frame fences without requiring an automatic scheduler. High-level virtual interfaces preserve backend selection while local state caches avoid repeated work. Static dispatch throughout would increase build complexity.

Controlled internal breaks allow coherent migration of engine, editor, both backends and test doubles together. Preserve public behavior, keep each change buildable and remove temporary adapters.

## Execution contract

The application thread owns scene extraction, graph compilation, upload publication, submission, UI and presentation. It freezes pass inputs and resolves resources before dispatch. Only explicitly worker-safe passes may record concurrently. Legacy callbacks and UI stay serial. Workers own their command storage, descriptor scratch, transient arenas, state caches and counters. No shared mutable registry or encoder. Join before submission and merge results in stable graph order. Keep callbacks and imports frame-local. Cache only structural plans keyed by dependencies, usages, queue assignments and relevant capabilities.

Passes declare reads, writes, stages and logical graphics, compute or transfer queues. Include compute pipeline binding, dispatch and copies in the shared contract. Compile hazards, including same-state writes, into batches at dependency boundaries. Derive producer signals, consumer waits and Vulkan queue-family transfers from actual use. Collapse logical queues onto one ordered queue when necessary. Metal may rely on tracked hazards only where sufficient, otherwise use explicit encoder or event synchronization. Report unsupported operations before recording.

Each physical queue has a monotonically increasing completion value. Use Vulkan timelines or ordered fence tracking with binary dependencies, and Metal events or ordered completion callbacks with serialized fallback. Only successful submissions publish tokens. Retain referenced objects through recording and all submitted uses. On partial failure discard unsubmitted work, retain submitted work until completion and stop dependent submissions. Device loss enters teardown without waiting on unsignaled values.

Presentation owns acquisition, image availability, render-finished signals and resize recovery. Import a drawable only for presentation work. Wait at first use and signal after final use. Release or recover an abandoned acquisition before reuse. Offscreen work needs no drawable. Preserve frame-slot throttling and wait for both GPU and presentation ownership before recycling swapchain resources.

## Binding and uploads

Select indexed tables or conventional bindings by device capabilities and matching shader reflection. Keep material semantics identical. Validate handle generations before encoding. Pin table entries referenced by a pass, including indirect material references. Publish replacements into fresh slots. Retire old slots, resources, pools and upload ranges only after every last-use token completes. Use aligned reusable staging arenas with dedicated oversized allocations and preserve mapped uniform writes where appropriate.

Keep native types inside backend and UI adapters. Cache pipeline, binding and dynamic state per list, invalidating on encoder or incompatible layout changes. Leave allocator sizes, task thresholds, native command buffer grouping and dispatch specialization to measured implementation choices.

## Proposed scope for approval

Start indexed binding with material-declared sampled textures and their samplers. Pin the full declared set. Buffers retain conventional bindings. Arbitrary GPU-generated indices are out of scope.

The application thread tracks each persistent resource across uploads and graphs. Export final state, access stages, queue ownership and outstanding reader and writer tokens after successful submission. Import that record before compiling the next use, including across frames. Derive waits and ownership transitions even on a structural cache hit. Require explicit initial state and readiness for external imports. Test upload to graph and graph to graph handoffs with delayed completion.

## Acceptance

- Deterministic CPU tests cover serial versus parallel order, delayed multi-queue completion, stale handles, staging wraparound, failed submission and graph cache invalidation.
- Compare Vulkan and Metal output for serial and parallel recording, conventional and supported indexed binding, transfer → compute → graphics, offscreen execution, resize and abandoned frames. Run native validation and editor smoke checks. Record unavailable hardware separately.
- Compare identical Release scenes and hardware before and after. Report median and p95 CPU recording and submission time, descriptor allocations, staging bytes, barrier calls, waits and GPU duration for small, single-pass-heavy and many-pass scenes. Require evidence before specializing dispatch or enabling parallel recording by default.
