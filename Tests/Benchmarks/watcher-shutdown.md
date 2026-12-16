# File watcher shutdown

On Apple M2, macOS Release, compare the same six asset manager tests with
the 500 ms polling interval unchanged. These times cover setup, asset work,
and shutdown. They are local observations, not CI timing thresholds.

| Wait implementation | Run 1 | Run 2 | Run 3 |
| --- | ---: | ---: | ---: |
| Fixed sleep at 588f90c | 3060 ms | 3056 ms | 3068 ms |
| Interruptible wait | 57 ms | 53 ms | 48 ms |

Run from the repository root after building Release.

```sh
bin/Release-macosx-AARCH64/Tests/Tests --gtest_filter='AssetManagerTests.LoadsAssetsOnOwnedExecutorAndWaitsForIdle:AssetManagerTests.ShutdownJoinsActiveReadsBeforeReturning:AssetManagerTests.ConcurrentRequestsShareOneCacheEntry:AssetManagerTests.RejectsPathsOutsideAssetTypeRoot:AssetManagerTests.RejectsSymlinkEscapesWhenSupported:AssetManagerTests.SteadyStateLookupAvoidsMetadataFileAccess' --gtest_repeat=3 | grep 'tests from .* ran'
```

Stop still joins an active scan. Waking a sleeping watcher now avoids
the final scan and the remaining wait before shutdown.
