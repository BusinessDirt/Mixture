# Runtime pipeline checks, 31 December 2026

At `776dd0f`, the macOS arm64 Release suite passed 271 tests without skips on an Apple M2, Xcode 26.0 and Vulkan SDK 1.4.335.0. The [graphics fixture](../GRAPHICS.md) used all five shaders, Vulkan synchronization validation and the Metal debug layer. Both editor smoke modes passed separately. Recovery deliberately breaks a shader, verifies continued drawing and observes generation 2 after repair. Stress exercises texture changes, resize and viewport reopening. Windows, Linux, physical device loss and discrete GPU behavior remain unverified.

## Metal editor sample

[Measurements](runtime-pipeline.json) in run order, one fresh process each, default window and presentation settings, disposable copies of the same assets, 120 warm-up frames and 600 measured frames. Reproduce with the Release editor and `--benchmark` as in Scripts/python/BenchmarkEditor.py. Set MIXTURE_DISABLE_PLAN_REUSE=1 only for the third run. Use `--no-ui --many-pass --parallel-recording` for the last run. The first three runs use the default scene and UI. The fourth checks that 64 passes actually recorded on workers, with a different workload.

| Revision and mode | Frame p50 (ms) | p95 | p99 | GPU median (ms) | Peak resident RAM (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 5ffe068 baseline | 16.668 | 17.363 | 17.827 | 0.642 | 190.844 |
| 776dd0f cached | 16.664 | 17.600 | 18.356 | 0.640 | 190.609 |
| 776dd0f uncached | 16.663 | 17.491 | 17.993 | 0.641 | 191.297 |
| 776dd0f parallel stress | 16.640 | 17.260 | 17.441 | 5.132 | 195.109 |

All samples exceeded 8.33 ms under this approximately 60 Hz presentation cadence. The JSON fields over60 and over120 count elapsed frames above each time threshold. They cannot identify actual missed display deadlines. Tail frame time increased in the cached run versus baseline. One sample per configuration cannot establish a repeatable throughput or latency improvement. No input-to-display measurement was taken.

## Resource checks

Vulkan placement is opt-in for matching color attachments with proven single-queue ordering. In SeparateStreamsStencilAndResolve, distinct images with matching output used 128 live bytes placed versus 256 pooled. Barrier calls rose from two to three. Both reached 67,109,120 allocator block bytes. Metal retained pooled resources. These numbers describe a small fixture and do not establish committed memory savings.

CameraReversalDuringShaderReload uses a mock spatial provider and a real CPU Slang compile. Its first-resident time bounds the initial combined drain, not a frame stall. Accounting covers logical payloads including retired pins. Driver allocation overhead, pipeline caches and staging have separate lifetimes. Decode scratch is estimated. One non-preemptive preparation may exceed the publication time budget.
