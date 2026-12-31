# Runtime verification and streaming implementation plan

> For agentic workers, use superpowers:executing-plans one PR at a time. All boxes describe future work.

**Goal** — Prove frame and graph safety before admitting streamed content.

**Architecture** — Reconcile #97 against the [runtime spec](../specs/2026-12-30-runtime-pipeline-design.md), [original plan](2026-12-30-runtime-pipeline.md) and [measurements](../../../Tests/Benchmarks/runtime-pipeline.md). Change existing paths only when a test demonstrates a gap.

**Tech stack** — Premake, C++23, Google Test, Python and the platform tools in each task.

**Spec** — [Roadmap](../../../ROADMAP.md) and [execution order and common gates](2026-12-31-execution-index.md).

## Global constraints

Apply the index gates to every task. Names below are proposed additions unless identified as existing. Paths use the index roots. Each PR owns its tests and evidence.

## Review focus

- Partial submission keeps pins.
- A cache hit cannot reuse imports.
- Queue overlap forbids unsafe aliasing.
- Cancelled demand cannot replace a newer revision.
- Retiring bytes count toward pressure.

## Phase 1 · frame retirement

**Files** — H/Core/{FrameClock,FrameCoordinator}.hpp, M/Core/{Application,FrameClock,FrameCoordinator}.cpp, H/Render/RHI/Completion.hpp, T/{CoreTests,ThreadingTests,RenderGraphTests}.cpp.

**Interfaces** — Retain `FrameClock::Advance(double)`, `TickInput::EndTick()` and existing coordinator admission. Add test helper `void CompleteQueue(uint32_t queue, uint64_t value)` with controllable per-queue completion.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// TickSequence
EXPECT_EQ(batch.count, 4u);
// PartialSubmitRetainsSlot
EXPECT_FALSE(resetBeforeLastCompletion);
EXPECT_EQ(lostFutures, 0u);
```

- [ ] Replay zero and multiple 1/60 s ticks, pause, step, resume and overload with a fake clock. Test saturated and single-worker scheduling, thrown recording tasks, skipped presentation and submission failing after one accepted queue.
- [ ] Verify joins on every exit path. Distinguish abandoned work from submitted tokens. Release frame storage only after all accepted queues signal. Repeat shutdown with a pending future and an unacquired drawable.
- [ ] Record slot wait, acquisition, queue delay, recording joins and event-to-present separately. Block phase 2 changes on a lost future, double release or early reset.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## Phase 2 · graph imports and handoffs

**Files** — M/Render/Graph/{RenderGraph,CompiledRenderGraph,SubmissionPlan,TransientPlan,RenderGraphResourceCache}.cpp, H/Render/RHI/{ResourceHistory,ResourceStates}.hpp, Mixture/src/Platform/{Vulkan,Metal}/Context.cpp, T/{RenderGraphTests,GraphicsTests,VulkanGraphicsTests}.cpp.

**Interfaces** — Use existing graph imports, submission plan and slot cache. Add test helper `auto ReplayGraph(bool cache, bool parallel) -> ReplayResult` returning pixels, import IDs, barriers and committed bytes.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// ChangedImportsOnHit
EXPECT_EQ(second.importID, currentID);
EXPECT_EQ(serial.pixels, parallel.pixels);
// ConcurrentQueues
EXPECT_NE(overlapping.regionA, overlapping.regionB);
```

- [ ] Replay alternating variants and changed callback captures on cache hits. Exercise dead passes, pending and completed transfers, queue family ownership, partial failure and alias chains in execution order. Require actual state and readiness for each new import.
- [ ] Compare all four cache and recording combinations. Verify every graph instance remains pinned to its slot. Keep pooled fallback when placement or queue ordering is unproven. Separate Vulkan family-transfer checks from Metal tracking.
- [ ] Run TransferRead, SerialParity, ComputeCopyChain and slot tests. Compare compile allocations, key time, hit rate, recording time, barriers and peak committed bytes. Require native pixel and synchronization evidence per capability before enabling aliasing.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## S1 · whole assets after phases 1–2 and A1–A3

**Files** — M/Assets/{AssetExecutor,UploadScheduler,AssetManager,ResidencyManager,AssetDependencies}.cpp, E/MainLayer.cpp, T/AssetTests.cpp, Tests/Benchmarks/runtime-pipeline.md.

**Interfaces** — Reuse `RequestAsset(UUID, uint32_t)` and `RegisterDemandProvider(Provider)`. Feed visibility and distance from frozen data. Use existing PublicationBudget and explicit stage limits.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// ReversalUnderPressure
EXPECT_LE(committedIncludingRetirement, residentLimit);
EXPECT_EQ(frameSubmissionsWhileReadBlocked, scheduledFrames);
EXPECT_EQ(publishedRevision, newestRevision);
```

- [ ] Replay CameraReversalDuringShaderReload with historical 2354-byte payload and 64 MiB pending limits separately from the larger GLB. Measure the imported working set and freeze its own budget before comparisons. Hold I/O and completion with independent latches.
- [ ] Trace compressed, scratch, decoded, staging, submitted, pinned and retiring bytes without double-counting shared allocations. Bound per-frame uploads and preparation. Defer temporary pressure, reject impossible requests and preserve last good revisions. Never drain a queue to free space.
- [ ] Run PinnedEviction, StaleUpload, SharedDemand and failed reload during reversal. Report cold and warm p50/p95/p99, missed deadlines, queue depth, GPU waits, first residency and peaks with identical camera, resolution and present mode.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## S2 · regress existing API alongside S1

**Files** — H/Assets/ResidencyManager.hpp, M/Assets/ResidencyManager.cpp, T/AssetTests.cpp.

**Interfaces** — Retain `RequestMipRange`, mesh LOD requests, `CancelRequest`, `SetStreamingPriority` and `FallbackPolicy::{Reject,Whole}`. Existing checked item needs regression evidence only.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// MockSpatialProvider
EXPECT_EQ(unsupported.Status(), ResidencyStatus::Unsupported);
EXPECT_NE(desired.Kind, resident.Kind);
```

- [ ] Test zero and overflowing ranges, unsupported detail, explicit fallback, independent shared-ticket cancellation, priority changes, provider reset and teardown. Keep desired and resident detail separate. Document application-thread subscription lifetime and thread-safe requests.
- [ ] Replay MockSpatialProvider and Detach with partial capabilities disabled even after S3. Do not reopen or duplicate #97 without a demonstrated regression.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## S3 · cooked detail after S1, S2 and A4

**Files** — New H/Assets/ChunkIndex.hpp, M/Assets/ChunkIndex.cpp, Scripts/python/CookPlayable.py. Edit M/Assets/{AssetExecutor,ResidencyManager,AssetManager,UploadScheduler}.cpp, E/MainLayer.cpp, T/AssetTests.cpp, Scripts/python/tests/test_cook_playable.py.

**Interfaces** — Add `auto ReadChunkIndex(std::span<const std::byte> header, uint64_t fileBytes) -> std::expected<ChunkIndex, std::string>`. Map UUID, detail and revision to offset, stored size, decoded size, codec and dependencies.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// ObsoleteRange
EXPECT_NE(residentRevision, cancelledRevision);
EXPECT_TRUE(previousPinValid);
// CorruptChunk
EXPECT_FALSE(ReadChunkIndex(overlap, fileBytes));
```

- [ ] Generate independently readable mip and LOD chunks from fixture variants. Version the table, validate count, overflow, overlap, dependency cycles and decoded limits before reads. Start with uncompressed chunks and reject unsupported codecs.
- [ ] Add bounded spatial prediction through the existing provider. Cancel obsolete ranges on reversal, recheck revision at publication and retain old GPU pins. Use replacement resources on nonsparse devices. Advertise capability only for supported targets.
- [ ] Replay rapid reversals with fixed CPU and GPU limits, compare speculative bytes and first-detail latency, then rerun S1 whole-only callers unchanged. Split hardware-specific changes by backend.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.
