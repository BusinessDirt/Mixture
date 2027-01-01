# Playable graph replay

Measured at 2ec5142 on macOS arm64, Apple M2, Xcode 26 Release, Metal. Each [entry](playable-handoffs.json) used a fresh disposable project, 120 warm-up and 600 measured frames, no UI, 4096 draws and 64 passes. One run per combination is a diagnostic comparison only. Reproduce from the root with the Release editor.

```sh
PYTHONPATH=Scripts/python python3 - <<'PY'
from BenchmarkEditor import measure, Path
editor = Path('bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor')
for disabled, parallel in [(False, False), (True, False), (True, True), (False, True)]:
    print(measure(editor, disable_reuse=disabled, workload="many-pass", parallel=parallel))
PY
```

| Reuse | Recording | Worker passes | Compile median ms | Record median ms | Join p95 ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Enabled | Serial | 0 | 0.0198 | 1.0843 | 0 |
| Disabled | Serial | 0 | 0.0636 | 1.0864 | 0 |
| Disabled | Parallel | 64 | 0.0780 | 0.4647 | 0.5164 |
| Enabled | Parallel | 64 | 0.0228 | 0.4662 | 0.5030 |

All modes reported zero median explicit barriers and zero transient allocations during sampling. RAM is process memory. These counters do not establish GPU committed bytes, hit rate, key time or pixel equality across all four modes. No aliasing or async capabilities were enabled by this check.

The 304-case validated XML run included RenderGraphTests.ReusesOnlyLayoutAndRefreshesImportsAndCallbacks, CacheHitNewWriter, KeepsAllRecordedGraphsUntilSlotCompletion, DisjointPersistentRangesKeepSeparateOwners and QueueHazards. TransientPlanTests.Overlap and AliasChainFollowsFirstUseRegardlessOfHandleOrder covered concurrent exclusion and ordered reuse. TransferRead and ComputeCopyChain passed on Metal and MoltenVK. VulkanGraphicsTests.SerialParity passed. Distinct queue families were simulated. Real cross-family handoffs still need native hardware.
