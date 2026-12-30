# Mixture Runtime Pipeline Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkboxes to track progress.

**Goal:** Maintain responsive input and sustained GPU throughput while streaming assets under bounded memory and work budgets.

**Architecture:** The application owns publication, scene boundaries and submission. A shared scheduler runs CPU work, an immutable render plan orders GPU use, and independent demands determine residency. Finish each phase before starting the next.

**Tech Stack:** C++23, Flecs 4.1.6, Vulkan, Metal, Premake, GoogleTest and Python build utilities.

**Spec:** [Approved runtime design](../specs/2026-12-30-runtime-pipeline-design.md) · [RHI contracts](../specs/2026-12-29-rhi-design.md) · [roadmap](../../../ROADMAP.md#runtime-streaming)

## Global Constraints

- Start from the integrated design. Recheck the checkout against source baseline `c73c3b7` before implementation. Keep each task independently buildable on a focused branch.
- Migrate callers, backend implementations and doubles together. Preserve persisted UUIDs, type values and handle magic. Document ownership, affinity, failure and cancellation on public APIs.
- Two slots, 60 Hz simulation, four catch-up ticks and a 120 Hz presentation workload (8.33 ms) are tunable starting values. Compare measured results before tuning.
- Workers never publish, submit or mutate unstaged world state. Never hold service locks across callbacks, joins, I/O or GPU waits.
- Retire after CPU borrowers and all physical queue consumers finish. Never assume frame number or token values across queues prove completion.
- Keep the editor usable at each commit. Defer spatial prediction, partial data loading and world partition to S3.

## Review Focus

1. A dropped drawable after an offscreen flush must not reset a busy slot twice (1.4).
2. A held key and a single press across zero or several ticks must produce distinct behavior (1.3).
3. Two structurally different plans with colliding hashes must not share barriers (2.2).
4. A release accepted before a failed acquire must survive retry (2.3).
5. A stale upload completing after cancellation and reacquisition must never replace newer content (3.5).

## File map and test cycle

Paths below use repository roots. New paired units place declarations under `Mixture/include/Mixture` and definitions under `Mixture/src/Mixture`. The frame coordinator owns timing and admission, graph compiler units own structural data, and asset services own demand and scheduling. Keep native operations under Platform. Regenerate projects after adding translation units with `python3 Scripts/python/Setup.py setup --yes` when needed.

For each task use the named GoogleTest cases and exact expectations below. Run **Check** from the root via context-mode with intent “build status, failed case, assertion, first relevant source line and skipped devices”.

```sh
python3 Scripts/python/BuildNative.py Tests
python3 Scripts/python/RunTests.py --configuration Release --output test-results/results.xml
```

Stop on build failure before running an older binary. Red means the named assertion fails or the specified new interface is absent. Green requires a fresh build, zero failed tests and execution of the named cases. Use deterministic fake clocks, barriers and controllable completion tokens. At commit steps stage only reviewed task paths, inspect `git diff --cached`, run `git diff --cached --check` and commit the indicated subject. Update the relevant ownership or graphics guide in the same commit.

Before 1.1 capture the baseline. At each phase gate run Check, `python3 Scripts/python/BuildNative.py Editor` and [graphics checks](../../../Tests/GRAPHICS.md), including windowed editor smoke and native validation. Record CPU, Vulkan, Metal and smoke evidence separately. A skipped device stays unverified. Keep hardware-dependent optimizations disabled on unverified paths. Compare identical Release hardware, resolution, present mode, workload, duration and camera trace. Separate cold and warm samples. Record p50/p95/p99, missed deadlines, CPU queue depth, GPU waits and memory peaks. Investigate regressions before advancing. Event-to-present measures a proxy for display latency.

---

## Phase 1 — Frame Loop

### 1.1 — schedule bounded dependency groups

**Files** — `Mixture/src/Mixture/Core/Threading/TaskSystem.cpp`, `Mixture/include/Mixture/Core/Threading/TaskSystem.hpp`, create `Mixture/include/Mixture/Core/Threading/JobGroup.hpp`, create `Mixture/src/Mixture/Core/Threading/JobGroup.cpp`.

**Interfaces** — `TaskSystem::SubmitFuture` → `Submit(Job, Priority, span<JobToken>)` → `JobToken, Join(JobToken)` → `JobResult`.

- [ ] Add cases in `Tests/src/ThreadingTests.cpp`. DiamondRunsOnce: both parents complete before child. SaturatedQueue: rejection resolves the group. ShutdownRace: every accepted future settles once.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Keep legacy futures. Add dependency counters, bounded external admission, local stealing, reserved critical capacity, background aging and cancellation propagation. Cooperative joins may execute independent work only. Instrument queue delay and join time.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(runtime): schedule bounded dependency groups`.

### 1.2 — share workers with Flecs

**Files** — create `Mixture/include/Mixture/Core/Threading/FlecsTasks.hpp`, create `Mixture/src/Mixture/Core/Threading/FlecsTasks.cpp`, `Mixture/src/Mixture/Scene/Scene.cpp`, `Mixture/include/Mixture/Scene/Scene.hpp`, `Mixture/src/Mixture/Core/Application.cpp`, `Mixture/include/Mixture/Core/Application.hpp`, `Mixture/THREADING.md`.

**Interfaces** — `1.1 Join` → `FlecsTasks::Progress(flecs::world&, float)` → `void`.

- [ ] Add cases in `Tests/src/ThreadingTests.cpp`. OneLane: serial fallback matches staged results. TwoWorlds: concurrent requests serialize without starving a barrier. Teardown: last world exits before hooks detach.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Install global task creation and join adapters before world creation. Reserve all required runnable participants before progression or switch to serial outside progression. Keep merges in Flecs. Drain worlds before scheduler shutdown.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(runtime): share workers with Flecs`.

### 1.3 — separate simulation and presentation clocks

**Files** — create `Mixture/include/Mixture/Core/FrameClock.hpp`, create `Mixture/src/Mixture/Core/FrameClock.cpp`, `Mixture/src/Mixture/Core/Application.cpp`, `Mixture/include/Mixture/Core/Application.hpp`, `Mixture/src/Mixture/Scene/Scene.cpp`, `Mixture/include/Mixture/Scene/Scene.hpp`, `Editor/src/MainLayer.cpp`, `Mixture/src/Mixture/Render/SceneRenderer.cpp`, `Mixture/include/Mixture/Render/SceneRenderer.hpp`.

**Interfaces** — `1.2 Progress` → `FrameClock::Advance(double seconds)` → `TickBatch {count, alpha, dropped}, Scene::Freeze(float alpha)` → `SceneView`.

- [ ] Add cases in `Tests/src/CoreTests.cpp`, `Tests/src/SceneRendererTests.cpp`. TickSequence: two half ticks yield 0 then 1, six ticks yield 4 with 2 dropped. InputEdges: one press survives a zero-tick frame and fires once across four ticks, held input applies four times. Teleport: previous equals current.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Use monotonic time, retain fractional residual and count dropped ticks. Pause discards elapsed time, step advances once, resume rebases. Add a fixed-update layer hook in `Mixture/include/Mixture/Core/Layer.hpp` and migrate the editor override in `Editor/include/MainLayer.hpp`. Keep layers and UI on real time. Advance only simulation at fixed rate. Interpolate presentation transforms, reset on spawn or replacement, sample local camera late and defer post-freeze mutations.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(runtime): separate simulation and presentation clocks`.

### 1.4 — split slot admission from image acquisition

**Files** — create `Mixture/include/Mixture/Core/FrameCoordinator.hpp`, create `Mixture/src/Mixture/Core/FrameCoordinator.cpp`, `Mixture/src/Mixture/Render/RHI/IGraphicsContext.cpp`, `Mixture/include/Mixture/Render/RHI/IGraphicsContext.hpp`, `Mixture/src/Platform/Vulkan/Context.cpp`, `Mixture/include/Platform/Vulkan/Context.hpp`, `Mixture/src/Platform/Metal/Context.cpp`, `Mixture/include/Platform/Metal/Context.hpp`, `Mixture/src/Mixture/Core/Application.cpp`, `Mixture/include/Mixture/Core/Application.hpp`, `Mixture/src/Mixture/Render/RenderStats.cpp`, `Mixture/include/Mixture/Render/RenderStats.hpp`.

**Interfaces** — `1.3 Advance` → `FrameCoordinator::TryAdmit()` → `optional<SlotLease>, Acquire(SlotLease&&)` → `optional<FrameLease>`.

- [ ] Add cases in `Tests/src/GraphicsTests.cpp`, `Tests/src/VulkanGraphicsTests.cpp`. FlushThenSkip: offscreen slot use and missing drawable cannot double-reset storage. DelayedQueues: both tokens required. DeviceLost: invalidate old epoch without infinite wait. LeaseAbort: release a reserved slot exactly once.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Add nonblocking readiness probes with bounded event pumping. Retain legacy Acquire wrapper. Separate slot and image timings. Preserve offscreen ownership by consuming the admission on flush and reacquiring before drawable use. Track accepted submissions on abort, even without presentation.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(runtime): split slot admission from image acquisition`.

### 1.5 — retire frame storage by consumer lifetime

**Files** — `Mixture/include/Mixture/Core/FrameCoordinator.hpp`, `Mixture/src/Mixture/Core/FrameCoordinator.cpp`, `Mixture/src/Mixture/Core/Application.cpp`, `Mixture/include/Mixture/Core/Application.hpp`, `Mixture/src/Mixture/Render/RHI/IGraphicsContext.cpp`, `Mixture/include/Mixture/Render/RHI/IGraphicsContext.hpp`, `Mixture/src/Mixture/Render/Graph/RenderGraph.cpp`, `Mixture/include/Mixture/Render/Graph/RenderGraph.hpp`, `Mixture/src/Mixture/Render/RenderStats.cpp`, `Mixture/include/Mixture/Render/RenderStats.hpp`, create `Mixture/include/Mixture/Core/Memory/FrameArena.hpp`, create `Mixture/src/Mixture/Core/Memory/FrameArena.cpp`.

**Interfaces** — `1.4 SlotLease` → `FrameArena::TryReset(bool cpuDone, span<RHI::QueueToken> pending)` → `bool`.

- [ ] Add cases in `Tests/src/MemoryTests.cpp`, `Tests/src/GraphicsTests.cpp`. EarlyReset: outstanding job or pending token prevents reuse. RecordingThrows: all jobs join and pins survive accepted work. Overflow: bounded fallback reports exhaustion.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Reset tick scratch after merge, worker scratch after join and declarations after last CPU use. Transfer GPU references into slot pins before graph clear. Keep command pools and descriptors until retirement. Wire input, publication, simulation, snapshot, acquire, recording and presentation in order. Track arena peaks, publication cost and event-to-present. Sample memory statistics at reduced cadence.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(runtime): retire frame storage by consumer lifetime`.

**Phase 1 gate** — Prove scheduler progress under saturation, tick determinism and safe reuse with delayed completion, missing drawables and device loss. Record worker joins and slot versus drawable waits.

## Phase 2 — Render Graph

### 2.1 — compile live versioned resource dependencies

**Files** — `Mixture/src/Mixture/Render/Graph/RenderGraphBuilder.cpp`, `Mixture/include/Mixture/Render/Graph/RenderGraphBuilder.hpp`, `Mixture/include/Mixture/Render/Graph/RenderGraphDefinitions.hpp`, `Mixture/src/Mixture/Render/Graph/SubmissionPlan.cpp`, `Mixture/include/Mixture/Render/Graph/SubmissionPlan.hpp`, `Mixture/src/Mixture/Render/Graph/RenderGraph.cpp`, `Mixture/include/Mixture/Render/Graph/RenderGraph.hpp`, `Mixture/src/Mixture/Render/SceneRenderer.cpp`, `Mixture/include/Mixture/Render/SceneRenderer.hpp`.

**Interfaces** — `existing builder` → `WriteVersion(RGResourceHandle, UseRange)` → `ResourceVersion, ReadVersion(ResourceVersion, UseRange)` → `void`.

- [ ] Add cases in `Tests/src/RenderGraphTests.cpp`. Overwrite: unused producer culled, Load preserves it. Roots: exports, effects, readback and presentation live. InvalidRange and Cycle: diagnostic includes pass and resource.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Lower legacy declarations and resolves to dense versions with buffer and mip ranges. Preserve legacy effects until migrated. Reject missing producers. Walk roots backwards then stably order physical read/write hazards. Use contiguous adjacency storage and record allocation counts.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(render): compile live versioned resource dependencies`.

### 2.2 — cache immutable graph variants

**Files** — create `Mixture/include/Mixture/Render/Graph/CompiledRenderGraph.hpp`, create `Mixture/src/Mixture/Render/Graph/CompiledRenderGraph.cpp`, `Mixture/src/Mixture/Render/Graph/RenderGraph.cpp`, `Mixture/include/Mixture/Render/Graph/RenderGraph.hpp`, `Mixture/src/Mixture/Render/Graph/SubmissionPlan.cpp`, `Mixture/include/Mixture/Render/Graph/SubmissionPlan.hpp`, `Editor/src/MainLayer.cpp`.

**Interfaces** — `2.1 ResourceVersion` → `CompilePlan(const GraphShape&)` → `Ref<const CompiledRenderGraph>, Instantiate(const CompiledRenderGraph&, FrameBindings)` → `RenderGraphInstance`.

- [ ] Add cases in `Tests/src/RenderGraphTests.cpp`. AlternatingAB: two warm variants hit. HashCollision: unequal inputs miss. Rebind: new imports, clear values and closures on hit. Resize: incompatible plan misses.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Lower templates and dynamic contributions together. Key all declarations, ranges, effects, descriptors, queue mapping and capability epoch. Compare full keys and pin active plans in a bounded cache. Keep frame bindings local. Measure declaration, key, lookup, compilation and instantiation separately.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(render): cache immutable graph variants`.

### 2.3 — unify recording and queue handoffs

**Files** — `Mixture/src/Mixture/Render/Graph/RenderGraph.cpp`, `Mixture/include/Mixture/Render/Graph/RenderGraph.hpp`, `Mixture/src/Mixture/Render/Graph/SubmissionPlan.cpp`, `Mixture/include/Mixture/Render/Graph/SubmissionPlan.hpp`, `Mixture/src/Mixture/Render/RHI/IGraphicsContext.cpp`, `Mixture/include/Mixture/Render/RHI/IGraphicsContext.hpp`, `Mixture/src/Platform/Vulkan/Context.cpp`, `Mixture/include/Platform/Vulkan/Context.hpp`, `Mixture/src/Platform/Metal/Context.cpp`, `Mixture/include/Platform/Metal/Context.hpp`, `Mixture/src/Platform/Vulkan/Command/List.cpp`, `Mixture/src/Platform/Metal/Command/CommandList.cpp`, `Mixture/src/Mixture/Core/Application.cpp`, `Mixture/include/Mixture/Core/Application.hpp`.

**Interfaces** — `2.2 Instantiate and 1.1 Submit` → `ExecuteFrame(RenderGraphInstance&, RHI::IGraphicsContext&)` → `SubmissionReceipt`.

- [ ] Add cases in `Tests/src/RenderGraphTests.cpp`, `Tests/src/GraphicsTests.cpp`, `Tests/src/VulkanGraphicsTests.cpp`. RetryAcquire: accepted release survives failed acquire. CacheHitNewWriter: updated waits. CollapsedQueues: no family transfer. SerialParity: identical readback and ordering.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Replace Execute and ExecuteBatches internals with one executor. Resolve range history and pins before recording. Dispatch only safe immutable groups, keep UI serial, join before submission. Batch compatible barriers outside encoders. Emit release, signal, wait and acquire for distinct queues with ownership changes only across families. Use tracked Metal ordering. Publish per-queue accepted tokens and outstanding readers/writers incrementally, even on failure.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(render): unify recording and queue handoffs`.

### 2.4 — alias proven disjoint transient allocations

**Files** — create `Mixture/include/Mixture/Render/Graph/TransientPlan.hpp`, create `Mixture/src/Mixture/Render/Graph/TransientPlan.cpp`, `Mixture/src/Mixture/Render/Graph/RenderGraphResourceCache.cpp`, `Mixture/include/Mixture/Render/Graph/RenderGraphResourceCache.hpp`, `Mixture/src/Mixture/Render/Graph/SubmissionPlan.cpp`, `Mixture/include/Mixture/Render/Graph/SubmissionPlan.hpp`, `Mixture/include/Mixture/Render/RHI/IGraphicsDevice.hpp`, `Mixture/src/Platform/Vulkan/Device.cpp`, `Mixture/include/Platform/Vulkan/Device.hpp`, `Mixture/src/Platform/Metal/Device.cpp`, `Mixture/include/Platform/Metal/Device.hpp`, `Tests/GRAPHICS.md`.

**Interfaces** — `2.3 submission dependencies` → `PlanRegions(const CompiledRenderGraph&, HeapLimits)` → `TransientPlan`.

- [ ] Add cases in `Tests/src/RenderGraphTests.cpp`, `Tests/src/GraphicsTests.cpp`, `Tests/src/VulkanGraphicsTests.cpp`. Overlap: independent queues cannot alias. OrderedReuse: compatible ordered versions share a region. RejectLoad: undefined first read rejected. Unsupported: pooled pixels identical.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Check reachability, memory type, alignment, size, usage and alias support. Exclude imports and pinned storage. Bind per-slot heaps with activation barriers and initialization. Require explicit native support including Metal heap synchronization. Keep pooled fallback. Compare peak committed bytes and barrier counts with aliasing disabled.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(render): alias proven disjoint transient allocations`.

**Phase 2 gate** — Compare serial, parallel, cached and uncached output with resize and changed imports. Require correct handoffs and no premature reuse. Record allocation, compile and aliasing measurements. Confirm roadmap A1–A3 fixtures before Phase 3.

## Phase 3 — Asset System

### 3.1 — aggregate whole-asset demand and expose S2 contracts

**Files** — create `Mixture/include/Mixture/Assets/ResidencyManager.hpp`, create `Mixture/src/Mixture/Assets/ResidencyManager.cpp`, `Mixture/src/Mixture/Assets/AssetManager.cpp`, `Mixture/include/Mixture/Assets/AssetManager.hpp`, `Editor/src/MainLayer.cpp`.

**Interfaces** — `RequestResidency(UUID, Detail, Priority, FallbackPolicy)` → `Ticket, QueryResidency(UUID)` → `ResidencySnapshot, RegisterDemandProvider(Provider)` → `Subscription`.

- [ ] Add cases in `Tests/src/AssetTests.cpp`. SharedDemand: cancel one ticket without cancelling another. MockSpatialProvider: unsupported mip and LOD targets report Unsupported or explicit whole fallback. Detach: no queued callback.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Implement whole RequestAsset, RequestMipRange and RequestMeshLOD through the common entry. Document thread-safe GetStreamingCapabilities, SetStreamingPriority and idempotent CancelRequest. Track effective, desired, pending and active detail. Collect visibility and distance on application thread. Complete each owned ticket once there, maintain demand until release and preserve existing GetAsset callers.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(assets): aggregate whole-asset demand and expose S2 contracts`.

### 3.2 — bound reads and schedule CPU decoding

**Files** — `Mixture/src/Mixture/Assets/AssetExecutor.cpp`, `Mixture/include/Mixture/Assets/AssetExecutor.hpp`, `Mixture/src/Mixture/Assets/AssetManager.cpp`, `Mixture/include/Mixture/Assets/AssetManager.hpp`, `Mixture/src/Mixture/Assets/AssetRegistry.cpp`, `Mixture/include/Mixture/Assets/AssetRegistry.hpp`, `Mixture/src/Mixture/Assets/AssetSerializer.cpp`, `Mixture/include/Mixture/Assets/AssetSerializer.hpp`, `Mixture/src/Mixture/Assets/AssetFileResolver.cpp`, `Mixture/include/Mixture/Assets/AssetFileResolver.hpp`, `Mixture/src/Mixture/Assets/Textures/TextureSerializer.cpp`, `Mixture/include/Mixture/Assets/Textures/TextureSerializer.hpp`.

**Interfaces** — `3.1 Ticket and 1.1 Submit` → `ReadAsync(LoadRequest, ReadCallback)` → `Admission, Decode(OwnedBytes, AssetMetadata)` → `Ref<IAsset>`.

- [ ] Add cases in `Tests/src/AssetTests.cpp`, `Tests/src/ThreadingTests.cpp`. SlowDecode: second read progresses. MissingCatalog: no frame-path file access for ticket requests. Pressure: no excess reservations. CancelRead: all reservations released.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Move discovery and metadata resolution to bounded portable I/O workers with shared sidecar locking. Preserve old synchronous entry points until callers migrate. Preindex UUIDs for runtime requests. Preserve synchronous legacy discovery outside frame-critical callers. Validate file and decoded sizes before reserving compressed, scratch and pending bytes. Schedule decode by priority with stale checks and chunking where supported.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(assets): bound reads and schedule CPU decoding`.

### 3.3 — resolve dependency revisions before activation

**Files** — create `Mixture/include/Mixture/Assets/AssetDependencies.hpp`, create `Mixture/src/Mixture/Assets/AssetDependencies.cpp`, `Mixture/src/Mixture/Assets/AssetManager.cpp`, `Mixture/include/Mixture/Assets/AssetManager.hpp`, `Mixture/src/Mixture/Assets/AssetRegistry.cpp`, `Mixture/include/Mixture/Assets/AssetRegistry.hpp`, `Mixture/src/Mixture/Render/ShaderLibrary.cpp`, `Mixture/include/Mixture/Render/ShaderLibrary.hpp`, `Mixture/src/Mixture/Render/Material.cpp`, `Mixture/include/Mixture/Render/Material.hpp`.

**Interfaces** — `3.2 decoded metadata` → `ResolveDependencies(UUID, Revision)` → `ActivationSet`.

- [ ] Add cases in `Tests/src/AssetTests.cpp`. Diamond: one texture load at highest demand. RequiredCycle: report UUID path. OptionalMissing: typed default. IncompatibleReflection: all prior bindings remain active.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Read A1–A3 UUID references. Maintain forward and reverse edges. Gate required resources, refine streaming edges and exclude build-only edges. Propagate priority and cancellation only while demand warrants it. Prepare compatible dependent pipelines and material overrides together.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(assets): resolve dependency revisions before activation`.

### 3.4 — budget batched uploads and track readiness

**Files** — create `Mixture/include/Mixture/Assets/UploadScheduler.hpp`, create `Mixture/src/Mixture/Assets/UploadScheduler.cpp`, `Mixture/src/Mixture/Assets/AssetManager.cpp`, `Mixture/include/Mixture/Assets/AssetManager.hpp`, `Mixture/include/Mixture/Render/RHI/UploadArena.hpp`, `Mixture/src/Mixture/Render/RHI/IGraphicsContext.cpp`, `Mixture/include/Mixture/Render/RHI/IGraphicsContext.hpp`, `Mixture/src/Platform/Vulkan/Context.cpp`, `Mixture/include/Platform/Vulkan/Context.hpp`, `Mixture/src/Platform/Metal/Context.cpp`, `Mixture/include/Platform/Metal/Context.hpp`, `Mixture/src/Mixture/Core/Application.cpp`, `Mixture/include/Mixture/Core/Application.hpp`.

**Interfaces** — `3.3 ActivationSet and 2.3 SubmissionReceipt` → `UploadScheduler::Pump(UploadBudget)` → `UploadReport`.

- [ ] Add cases in `Tests/src/AssetTests.cpp`, `Tests/src/GraphicsTests.cpp`, `Tests/src/VulkanGraphicsTests.cpp`. RingWrap: delayed token protects aligned slices. Oversized: chunk or reject beyond dedicated cap. BusyFrame: defer ordinary requests without blocking. TransferRead: uploaded pixels visible on both queue mappings.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Replace per-candidate flushes with application-thread batches before drawable acquisition. Budget preparation time, bytes, outstanding bytes, spills and submissions. Register texture and mesh upload preparation using roadmap fixtures. Keep staging and destinations pinned through completion. Import actual range state, token and owner through the graph executor.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(assets): budget batched uploads and track readiness`.

### 3.5 — publish revisions atomically and account for retirement

**Files** — `Mixture/include/Mixture/Assets/ResidencyManager.hpp`, `Mixture/src/Mixture/Assets/ResidencyManager.cpp`, `Mixture/src/Mixture/Assets/AssetManager.cpp`, `Mixture/include/Mixture/Assets/AssetManager.hpp`, `Mixture/src/Mixture/Render/ShaderLibrary.cpp`, `Mixture/include/Mixture/Render/ShaderLibrary.hpp`, `Mixture/src/Mixture/Render/SceneRenderer.cpp`, `Mixture/include/Mixture/Render/SceneRenderer.hpp`, `Mixture/include/Mixture/Core/Memory/LRUCache.hpp`, `Mixture/src/Mixture/Core/Application.cpp`, `Mixture/include/Mixture/Core/Application.hpp`.

**Interfaces** — `3.4 UploadReport and 1.4 slot pins` → `PublishReady(PublicationBudget)` → `PublicationReport, PinResident(UUID)` → `RevisionPin`.

- [ ] Add cases in `Tests/src/AssetTests.cpp`, `Tests/src/SceneRendererTests.cpp`. StaleUpload: cancelled A finishes after reacquired B and cannot overwrite B. PinnedEviction: retiring bytes remain charged. FailedReload: prior UUID, magic and GPU data survive. Shutdown: no callbacks after detach.
- [ ] Run Check and confirm the new contract fails for the expected reason.
- [ ] Separate request sequence, record generation and revision. Recheck currency and completion before a no-fail group swap. Notify outside locks within a time budget. Freeze pins or typed fallbacks into render inputs. Evict unpinned low-value detail with hysteresis, defer at capacity, count live and retiring CPU/GPU allocations once. Stop providers and watchers, drain I/O and jobs, retire uploads and frames before device teardown.
- [ ] Run Check again and verify all named cases pass. Record any missing hardware evidence separately.
- [ ] Review and commit `feat(assets): publish revisions atomically and account for retirement`.

**Phase 3 gate** — Replay camera reversals with a fixed byte budget during shader reload. Verify first-resident latency, bounded committed bytes, callback ordering and stable whole-asset consumers. Report S1 and S2 evidence separately in ROADMAP.md. S3 remains future work after A4.
