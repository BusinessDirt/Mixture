# Runtime pipeline checks, 31 December 2026

At `8864c7a`, the macOS arm64 Release suite passed 274 tests without skips on an Apple M2, Xcode 26.0 and Vulkan SDK 1.4.335.0. The [graphics fixture](../GRAPHICS.md) used all five shaders, Vulkan synchronization validation and the Metal debug layer. All 48 Python utility tests passed. Both editor smoke modes passed separately. The macOS smoke and benchmark launches passed `-ApplePersistenceIgnoreState YES` to avoid a recovery dialog without changing preferences. Recovery deliberately breaks a shader, verifies continued drawing and observes generation 2 after repair. Stress exercises texture changes, resize and viewport reopening. Windows, Linux, physical device loss and discrete GPU behavior remain unverified.

## Metal editor sample

[Measurements](runtime-pipeline.json) in run order, one fresh process each, default window and presentation settings, disposable copies of the same assets, 120 warm-up frames and 600 measured frames. Reproduce with the Release editor and `--benchmark` as in Scripts/python/BenchmarkEditor.py. Set MIXTURE_DISABLE_PLAN_REUSE=1 only for the third run. Use `--no-ui --many-pass --parallel-recording` for the last run. The first three runs use the default scene and UI. The fourth checks that 64 passes actually recorded on workers, with a different workload.

| Revision and mode | Frame p50 (ms) | p95 | p99 | GPU median (ms) | Max sampled RAM (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 5ffe068 baseline | 0.692 | 1.188 | 3.168 | 0.983 | 187.188 |
| 8864c7a cached | 0.784 | 1.755 | 3.218 | 0.958 | 77.703 |
| 8864c7a uncached | 0.778 | 1.775 | 2.981 | 0.805 | 77.750 |
| 8864c7a parallel stress | 3.320 | 4.551 | 4.656 | 2.947 | 195.141 |

All 600 samples per run fell within 8.33 ms. A previous paced session on this machine measured roughly 16.67 ms per frame. Compare only runs within the same session. The JSON fields over60 and over120 count elapsed frames above each time threshold. They cannot identify actual missed display deadlines. Tail frame time increased in the cached run versus baseline. One sample per configuration cannot establish a repeatable throughput or latency improvement. RAM is sampled less frequently on the new branch and short runs may miss the peak. No input-to-display measurement was taken.

## Resource checks

Vulkan placement is opt-in for matching color attachments with proven single-queue ordering. In SeparateStreamsStencilAndResolve, distinct images with matching output used 128 live bytes placed versus 256 pooled. Barrier calls rose from two to three. Both reached 67,109,120 allocator block bytes. Metal retained pooled resources. These numbers describe a small fixture and do not establish committed memory savings.

CameraReversalDuringShaderReload uses a mock spatial provider and a real CPU Slang compile. Its first-resident time bounds the initial combined drain, not a frame stall. Accounting covers logical payloads including retired pins. Driver allocation overhead, pipeline caches and staging have separate lifetimes. Decode scratch is estimated. One non-preemptive preparation may exceed the publication time budget.
