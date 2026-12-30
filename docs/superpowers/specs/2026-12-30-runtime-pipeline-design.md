# Mixture runtime pipeline

Approved design · 30 December 2026 · source baseline `c73c3b7` · [Implementation plan](../plans/2026-12-30-runtime-pipeline.md)

Mixture should keep input responsive while sustaining CPU and GPU throughput as assets stream in. A frame may depend on a specific resident revision. It must never wait on an ordinary background file request. The editor and runtime share these rules on Vulkan and Metal.

Breaking API changes are acceptable. Migrate callers, test doubles and backends together at each boundary. Preserve saved IDs, type values, handle validity across reload and existing editor functionality. Extend the [RHI design](2026-12-29-rhi-design.md) with explicit scheduling and residency. The [roadmap](../../../ROADMAP.md#runtime-streaming) tracks the large-world extension. This scope excludes a dedicated render thread, a new graphics backend and actual world partitioning.

## Approaches and decisions

| Decision | Alternatives considered | Selected approach and cost |
| --- | --- | --- |
| CPU execution | A serial coordinator with isolated workers is simple. A dedicated render thread overlaps frames but queues snapshots and adds latency. | A dependency scheduler shares CPU capacity across systems. Application-thread ownership stays explicit. Scheduling must guarantee progress under load. |
| ECS | Independent workers compete for cores. Owning ECS scheduling duplicates staging and dependency logic. | Keep Flecs pipelines and adapt its task hooks to engine workers to reduce maintenance. |
| Rendering | Rebuilding every frame spends CPU time on stable work. Static graphs complicate editor changes. | Persistent templates and dynamic declarations share a compiler and executor. Cache validity becomes an explicit contract. |
| Streaming | Reference counts alone cannot enforce budgets. A manager that embeds camera and world logic couples policy to storage. | Independent demand providers feed one residency manager. It reconciles competing requests and accounts for pinned revisions. |

## Cross-system contract

```text
Application    admit slot → input → publish → simulate → freeze scene → declare → submit → present
CPU workers                            Flecs jobs ↗      cull → prepare → record ↗
Streaming      demand → read → decode → prepare → bounded upload → ready for a later publication
GPU            previous submissions → signal queue tokens → retire eligible storage
```

Three graphs answer different questions. CPU edges govern when work can run. Render edges govern GPU ordering and memory visibility. Asset edges govern which revisions may become active. Recording two dependent GPU passes concurrently is legal when their CPU inputs are immutable and independent.

A frame number identifies an iteration. A slot identifies reusable storage. A queue token identifies accepted GPU work on a physical queue. Never infer completion from a frame count or compare values across queues. Retire an object only after all CPU borrowers release it and every queue that used it completes its last token. A join token can replace several tokens only when it demonstrably waits on all of them.

## Phase 1 — Frame Loop

### Current path

[Application::Run](../../../Mixture/src/Mixture/Core/Application.cpp#L116) samples elapsed time, collects non-distribution memory statistics, polls events, publishes candidates and dispatches callbacks before updating layers. [MainLayer](../../../Editor/src/MainLayer.cpp#L140) forwards the variable delta to the scene's Flecs world. Graph clearing precedes acquisition. A failed acquisition skips drawing. Input can age during a subsequent slot wait.

[TaskSystem](../../../Mixture/src/Mixture/Core/Threading/TaskSystem.cpp) shares one mutex-protected FIFO. [RecordParallel](../../../Mixture/src/Mixture/Render/RHI/IGraphicsContext.cpp#L124) partitions eligible passes by count across at most four lanes and joins futures. Queue contention, uneven lanes, per-frame memory statistics and publication bursts are profiling hypotheses. No timing improvement is claimed.

### Ownership and scheduling

The application thread owns window events, UI, structural scene mutation, publication, extraction boundaries, submission and presentation. Workers run declared jobs on staged ECS data or immutable snapshots. The watcher reports changes only. Blocking file operations use a separate bounded service.

Use dependency counters, worker-local queues with stealing, bounded external admission and prioritized ready work. Reserve capacity for frame-critical work. Age background jobs, cap their concurrency and split long decodes where possible. Never hold a registry or scheduler lock across callbacks, I/O, joins or GPU waits. A rejected task must fail its group explicitly. Drain accepted jobs to completion or a reported cancellation, including on scheduling failure. Cooperative waits may run independent work only.

Flecs 4.1.6 exposes global task creation and join hooks and per-world task-thread configuration. Install once before world creation, retain the adapter through final world destruction and configure outside progression. Reserve enough simultaneously runnable lanes for every participant before entering a synchronized update. Serialize competing world updates or use serial progression when capacity is insufficient. Keep Flecs responsible for staging and merges. Never block all workers behind queued barrier participants.

### Frame admission and clocks

1. Pump events while waiting for capacity. Separate slot retirement from drawable acquisition. Reclaim completed slots, then sample current input before simulation. Keep legacy offscreen upload flushes outside an acquired lease and account for any slot they consume. Do not reset a reserved slot twice.
2. Publish bounded ready changes and dispatch notifications outside locks before scene update. Accumulate monotonic elapsed time. Run fixed ticks with held input on every tick and consume each edge once, retaining edges across zero-tick frames.
3. Retain previous and current presentation transforms. Interpolate with residual time divided by tick duration into a frozen view. Reset history on spawn, teleport and scene replacement. Sample local camera look late without feeding presentation values back into simulation. Keep UI and streaming on real time.
4. Acquire a drawable late, build UI and declare rendering from the frozen view. Defer UI scene mutations after freeze to the next safe boundary. Join recording groups before submission. Retain the frame lease through presentation or unwind. On an unavailable drawable, keep pumping events and servicing bounded maintenance without busy spinning.
5. Record accepted tokens even on partial failure. Release unsubmitted work once CPU users stop. On device loss invalidate the device epoch, stop submission and tear down through backend recovery without waiting forever on impossible tokens.

Proposed tuning defaults are a 120 Hz presentation workload (8.33 ms), 60 Hz simulation, two slots and four catch-up ticks. Drop excess whole ticks with a diagnostic while retaining the fractional remainder for interactive play. Pause discards paused elapsed time, single-step advances one tick and resume resets the clock. Interpolation can add one tick of latency. Measure camera response separately. These are tunable proposals, not performance guarantees.

### Storage and retirement

| Storage | Earliest safe reset |
| --- | --- |
| Tick scratch | Flecs merge and all tick readers complete |
| Worker scratch | Job group completes and no escaped views remain |
| Frame declarations and snapshot | Last CPU consumer completes, GPU references transferred to slot pins |
| Command pools, descriptors, GPU-visible arenas | All associated queue tokens complete |
| Streaming data and staging slices | Last decode or copy consumer completes, independently of frame number |

[Vulkan](../../../Mixture/src/Platform/Vulkan/Context.cpp#L291) already waits on slot and batch tokens before resetting pools. [Metal](../../../Mixture/src/Platform/Metal/Context.cpp#L63) waits on the pending command buffer. Preserve these guarantees. Track arena peaks and bounded overflow. A graph allocator reset cannot reclaim memory referenced by submitted work.

**Exit evidence.** With a fake clock and delayed completions, test zero and multiple ticks, pause, overload, starvation, one-worker fallback, recording exceptions, skipped presentation and partial submission. Verify no early reset or lost future. Capture slot wait, drawable acquisition, queue delay, recording joins and event-to-present timing separately.

## Phase 2 — Render Graph

### Current path

[MainLayer](../../../Editor/src/MainLayer.cpp#L169) extracts a view. [SceneRenderer](../../../Mixture/src/Mixture/Render/SceneRenderer.cpp#L169) declares color, depth and sampled resources. [Compilation](../../../Mixture/src/Mixture/Render/Graph/RenderGraph.cpp#L431) compares an exact structural key with one previous layout. Hits still rebuild the key and restore pass data. Misses run [culling, dependency sorting, lifetime analysis and barrier planning](../../../Mixture/src/Mixture/Render/Graph/SubmissionPlan.cpp#L269). Sorting allocates adjacency vectors, hash sets and reader/writer maps. Culling conservatively retains imported writes and passes without writes.

The application's Execute path pools resources by completed slot and supports parallel recording. ExecuteBatches handles persistent histories and explicit queues. Releasing a logical handle after its last pass does not establish physical aliasing. Unify these paths before introducing streaming imports.

### One compiler and executor

1. Templates declare stable structure. Dynamic contributions include editor views and readbacks. Lower both into dense resource IDs and versioned writes. Attachment loads consume the previous version. Track reads, writes, resolves, mip and buffer ranges. Reject invalid ranges, cycles and missing producers with pass and resource names.
2. Mark presentation, exports, readbacks and explicit effects as roots. Preserve legacy implicit effects until callers declare them. Traverse producers backwards, then stably order live passes. Preserve read-after-write, write-after-read and write-after-write constraints for shared storage.
3. Cache immutable plans in a bounded cache. Include topology, versions, descriptors, ranges, load/store operations, effects, physical queue mapping and capability epoch. Compare full structural inputs on hash collisions. Evict only unused plans or keep active plans pinned. Invalidate incompatible layouts on resize or device changes.
4. Instantiate fresh callbacks, clear values, imports, resource pins and readiness every frame. Resolve persistent history per range, including initial state, owner, last writer and outstanding readers. Recompute external waits on every hit. Resolve physical storage before scheduling eligible recording jobs. Keep UI and unsafe callbacks serial.
5. Batch compatible barriers at pass boundaries. Encode visibility and transitions plus release, signal, wait and acquire where queues require them. Vulkan distinguishes physical queue ordering from queue-family ownership. Metal currently uses tracked resources on one ordered queue between encoders. Collapse redundant handoffs without dropping required visibility.
6. Submit in deterministic dependency order. Update history only for accepted submissions, including releases whose acquire has yet to run. Preserve pins and recovery state on partial failure. Keep a serial reference mode.

### Physical transient aliasing

Assign compatible regions only when all uses of the previous occupant happen before first use of the next across every queue. Pass indices alone are insufficient. Validate heap class, size, alignment, usage and backend alias support. Exclude imported and persistent resources. Insert backend alias synchronization and require initialization before reading new contents. Keep slot heaps separate until retirement. Fall back to pooled resources on unsupported devices. Never assume Metal tracked-resource ordering alone covers untracked aliased heaps.

**Exit evidence.** Compare cached, uncached, serial and parallel output on identical fixtures. Test alternating variants, changed imports on hits, dead passes, partial queue failure and overlapping queues that prohibit aliasing. Measure compile allocations, key construction, hit rate, recording time, barrier counts and peak committed transient bytes. Verify native synchronization and output on both backends before enabling aliasing per capability.

## Phase 3 — Asset System

### Current path

[AssetManager](../../../Mixture/src/Mixture/Assets/AssetManager.cpp#L286) can resolve sidecar metadata synchronously on a registry miss. One [executor](../../../Mixture/src/Mixture/Assets/AssetExecutor.cpp) reads and decodes files. Pending bytes and resident LRU bytes are bounded. Publication defaults to eight candidates and can flush per prepared candidate. Shader and texture serializers exist. ShaderLibrary registers an uploader. A CPU cache entry alone cannot establish GPU readiness.

[Vulkan uploads](../../../Mixture/src/Platform/Vulkan/Context.cpp#L163) use a 4 MiB arena with dedicated fallback and a graphics-family upload queue. Dedicated spills and retained references can outlive logical eviction. Count limits alone do not bound bytes or publication latency.

### Demand, dependencies and publication

Camera, gameplay, editor and future spatial providers submit independent requests. Aggregate by UUID and compatible range, taking the highest priority and union of required detail. Age pending requests and use eviction hysteresis. Removing a requester drops only its demand. Pins protect active consumers. Evict low-value unpinned detail first. Charge retiring allocations until physically reclaimed. If pins exhaust capacity, defer demand and expose pressure.

Resolve catalog metadata off the frame path under the shared sidecar lock. Store forward and reverse UUID dependencies. Required dependencies gate activation, optional ones use typed fallbacks, streaming edges refine later and build-only edges stay offline. Reject required cycles with a dependency path. Coalesce shared loads and propagate priority. A material needs compatible shader reflection and bindings before activation. Missing optional textures use defaults. Prepare dependent materials and pipelines before publishing a shader change.

```text
Demand → resolve → read → decode → validate dependencies → prepare → submit upload
       → observe completion → publish at frame boundary → notify → retire old revision
```

Reserve compressed, scratch, decoded, staging and resident bytes before starting each stage. Stop upstream admission on pressure. Batch copies within byte, CPU-time, submission and outstanding-transfer limits. Recycle aligned ring slices by transfer completion. Chunk oversized work or use a separately capped dedicated allocation. Report impossible requests explicitly. Never synchronously drain the GPU to make space.

Phase 3 initially publishes GPU assets after asynchronous completion observation. Import the actual state, token and ownership into Phase 2 even after completion. Ownership and visibility may still need transitions. Phase 2 must support pending tokens for other imports. A frame uses the last valid revision or a fallback while loading.

Preserve UUID and handle magic across reload. Separate runtime record generation, request sequence, content revision and resident detail. Reject stale results before expensive work and again at publication. Prepare all fallible work before an application-thread commit that swaps compatible records together. Notify after commit outside locks. Failed, cancelled or superseded candidates never displace the active revision. Submitted stale uploads still retire by token. Remove subscriptions on detach. Stop demand and watchers, drain I/O and worker jobs, retire GPU consumers and only then destroy their dependencies.

### S1 and S2 public contracts

These are proposed documented API placeholders for implementation alongside continuous whole-asset streaming. No callable APIs are added by this design.

| Operation | Contract |
| --- | --- |
| RequestAsset / RequestResidency | Thread-safe request by UUID, target detail, priority and explicit fallback policy. Return an owned ticket or an admission error. |
| RequestMipRange / RequestMeshLOD | Validate ranges. Return Unsupported for unavailable detail unless the caller permits whole-asset fallback. Report the effective target. |
| QueryResidency / GetStreamingCapabilities | Thread-safe snapshots distinguish desired, pending and resident detail, failure, active revision and supported operations. |
| SetStreamingPriority / CancelRequest | Thread-safe updates by ticket. Cancellation is idempotent and cannot revoke other tickets or existing frame pins. |
| RegisterDemandProvider | Application-thread registration returns an owned subscription. Collect immutable demands at a safe boundary and detach before provider destruction. |

Ticket completion reports publication, failure or cancellation exactly once on the application thread. A live ticket maintains demand until released. A request is a preference, not a guarantee of permanent residency. Snapshot acquisition pins the selected immutable revision for current use.

S3 adds spatial prediction and independently addressable cooked chunks with offsets, validated sizes, codecs and per-range dependencies. Support replacement resources where sparse residency is unavailable. Exercise S2 with a mock spatial provider before shipping S1. Existing whole-asset callers and frame scheduling must remain unchanged.

**Exit evidence.** Use deterministic delayed reads, completions and camera reversals. Cover pressure, shared requests, failed shader reload, dependency cycles, stale uploads, pinned eviction, unsupported detail, callback removal and shutdown. Verify the prior revision remains usable and total committed bytes include retirement.

## Validation and remaining choices

Compare Release builds on the same hardware, resolution, present mode, scene, camera trace and streaming workload. Separate cold loads from warm runs. Report p50, p95 and p99 frame times, missed presentation deadlines, CPU queue depth, GPU waits, time to first resident detail and memory peaks. Event-to-present is a proxy. Measure display latency separately where equipment permits. Record CPU tests, hardware checks and editor smoke runs separately under [graphics checks](../../../Tests/GRAPHICS.md). No benchmark or hardware result is asserted here.

The builder selects queue primitives, portable I/O implementation, cache replacement policy, native heap APIs and initial byte limits from measurements. Preserve bounded behavior and diagnostics. Phase 2 depends on demonstrated Phase 1 retirement safety. Phase 3 depends on demonstrated Phase 2 import and handoff correctness and the roadmap's asset contracts, mesh and material fixtures.
