# Playable integration evidence

Base de6b7c7. One integration branch, codex/playable-integration. Each phase merges locally before the single PR to master. See [execution index](2026-12-31-execution-index.md) for commands and sequencing.

## Verification prerequisites

Branch codex/playable-verification. The workspace test initially failed because Opal, Tests and Editor were absent. The Release exporter now writes one database for four first-party targets and restricts forced mxpch.hpp inclusion to Mixture. The regression covers flag isolation and dependency exclusion.

Local Apple M2, macOS 26.5, Xcode 26.0, Apple Clang 17, Vulkan SDK 1.4.335.0 and MoltenVK 1.4.0. Commands from the index used for each local batch include both BuildNative.py targets, Python discovery and the five-shader [graphics validation invocation](../../../Tests/GRAPHICS.md) with Metal debug layer, Vulkan synchronization validation and Release XML. The SDK's MoltenVK ICD and explicit layer paths were selected.

- Premake compdb exported 84 Mixture, 12 Tests, 9 Editor and 2 Opal commands. LLVM 23.1.8 clang-tidy processed MainLayer.cpp, AssetTests.cpp, AssetRegistry.cpp and Opal/Log.cpp. Three pre-existing AssetTests style and copy diagnostics. No C++ edits in this batch.
- Python 49 passed, native XML 279 passed, zero failures, errors or skips. Editor built. actionlint 1.7.12 passed on .github/workflows/build.yml.
- Pending native Windows and Ubuntu, hosted macOS and final PR evidence. No automatic trigger changes. The historical plan stays at its current location pending reconciliation of native graphics and latency evidence.

## A1 asset identity

Reapplied the explicit 1–5 wire values from bc7c631 without its documentation history. Added a nested catalog regression for repeat discovery, mismatched type, orphan metadata and absent metadata. Existing duplicate, failed-reload and malformed records tests remain enabled. clang-format passed on IAsset.hpp and AssetDiscoveryTests.cpp. clang-tidy passed on the new unit and AssetSerializer.cpp with the changed header selected. Both Release targets built. Python 49 passed, native 280 passed with validation and no skips.

## A2 CPU import and upload sizing

GltfTests.MatchesLegacyTriangle failed before implementing the GLB path. The 832-byte generated fixture now matches every legacy attribute. Interleaved four-vertex geometry, six indices, malformed accessors, invalid indices and truncated files are covered. The pinned MIT cgltf dependency has no external loading path in the importer. Limit source to 16 MiB, parser allocations to 8 MiB and decoded geometry to four times the file size. Preserve the old 4096-byte text limit.

Ran the common validation and format gates. LLVM modernization produced invalid range calls in the test, corrected before verification. Excluded unrelated automatic modernization in existing files. AssetManager::Decode intentionally takes ownership so the moved compressed buffer dies before the reservation is released. The local suppression documents that lifetime. clang-tidy passed on GltfImporter.cpp, RuntimeAssets.cpp, AssetManager.cpp and GltfTests.cpp. Both Release builds passed. Python 49 passed, native XML 283 passed without skips. These checks do not establish native GLB draw parity.
