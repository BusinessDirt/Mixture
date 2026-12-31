# Verification and documentation implementation plan

> For agentic workers, use superpowers:executing-plans one PR at a time. All boxes describe future work.

**Goal** — Make every claim traceable to a tested revision and an executed step.

**Architecture** — Keep opened-only PR checks and existing manual scopes. Separate compilation, CPU tests, device checks and editor smoke. Use the [build guide](../../../.github/BUILD.md) and [PR template](../../../.github/pull_request_template.md).

**Tech stack** — Premake, C++23, Google Test, Python and the platform tools in each task.

**Spec** — [Roadmap](../../../ROADMAP.md) and [execution order and common gates](2026-12-31-execution-index.md).

## Global constraints

Apply the index gates to every task. Names below are proposed additions unless identified as existing. Paths use the index roots. Each PR owns its tests and evidence.

## Review focus

- An older head cannot certify a later push.
- An excluded job may be green.
- Missing XML is a failure.
- A skipped device test cannot establish hardware parity.
- A moved guide may leave broken relative links.

## V1 · toolchains and evidence first

**Files** — vendor/premake/customizations/common_config.lua, Mixture/premake5.lua, Opal/premake5.lua, Editor/premake5.lua, Tests/premake5.lua, Scripts/python/{BuildMatrix,BuildNative,RunTests}.py, Scripts/python/tests/test_workflow_matrix.py, .github/workflows/build.yml, .github/BUILD.md.

**Interfaces** — Use existing quick, tests and full scopes and platform inputs. Compare PR head with run head and record the checked-out merge commit independently. No trigger changes or automatic dispatch.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// Evidence acceptance predicates for each selected runner
EXPECT_EQ(runHead, reviewedHead);
EXPECT_TRUE(buildTestsRan && runTestsRan && xmlTests > 0);
EXPECT_EQ(xmlFailures + xmlErrors, 0u);
```

- [ ] Check generated Debug, Release and Dist dialects for Mixture, Opal, Editor and Tests. Keep third-party settings unchanged. Preserve Build on ubuntu-latest, Build on windows-latest and Build on macos-latest. Replay missing, all, individual and excluded inputs.
- [ ] Inspect `gh pr view "$PR" --json headRefOid`, `gh run view "$RUN" --json headSha,event,jobs,url` and `gh run download "$RUN" -D "$OUT"` with an empty destination. Check each artifact belongs to that run. Parse tests, failures, errors, skips and disabled cases. Inspect actual build, test and Editor step conclusions.
- [ ] Record ubuntu-24.04, windows-2022 and macos-15 separately. Require native Windows and Ubuntu Editor builds in addition to Tests for Phase 1. A full run may be dispatched only when requested. Preserve explicit unknowns until available.
- [ ] Run `python3 -m unittest discover -s Scripts/python/tests -v` and `actionlint .github/workflows/build.yml`. Verify if-no-files-found remains error. Record compiler and SDK per runner. Treat missing actionlint as unverified.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## V2 · C++23 adoption evidence

**Files** — M/Assets/AssetSerializer.cpp, H/Assets/IAsset.hpp, T/AssetTests.cpp, ROADMAP.md.

**Interfaces** — Preserve internal std::expected decoding, std::to_underlying persistence and the public bool API. Verify the reviewed revision rather than copying the historical totals.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// SidecarCompatibility
EXPECT_EQ(textureWireValue, 1u);
EXPECT_EQ(sceneWireValue, 5u);
EXPECT_FALSE(oversizedAccepted);
```

- [ ] Replay CRLF, malformed duplicate fields, field bounds, short reads, concurrent first load and rename, failed reload and atomic publication. Inspect A1 explicit values and feature diagnostics under each standard library.
- [ ] Attach each actual XML case and failure reason to a separate adoption PR. Only mark the adoption item after equivalent native evidence covers the reviewed revision.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## V3 · compilation database and static analysis coverage

**Files** — Scripts/CompileCommands.lua, new Scripts/python/tests/test_compile_commands.py, .clang-format and local .clang-tidy, .github/BUILD.md.

**Interfaces** — Preserve the Mixture export. Extend the Premake action to aggregate enabled first-party targets once per workspace with each target’s resolved Release flags. Keep machine paths in ignored build output. Review any tracked tidy configuration separately from the user’s local file.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// Compilation database acceptance predicates
EXPECT_TRUE(hasEditorMainLayer && hasAssetTests && hasRuntimeAssets);
EXPECT_FALSE(hasVendorTranslationUnits);
```

- [ ] First inspect the database for missing test and editor files. Add a generation test comparing normalized paths, includes, defines, dialect, SDK, target architecture and PCH treatment against native commands. Include active Objective-C++ files only on macOS. Avoid duplicate output overwrites.
- [ ] Use native exported target commands until the aggregate export passes. Never analyze Editor or Tests with guessed Mixture flags. Report zero matches as missing coverage. Use header consumers for header edits.
- [ ] Run `vendor/premake/bin/premake5 compdb` then compare changed units against build/compile_commands.json. Verify at least one real unit per modified target and keep third-party paths excluded. Record LLVM version and active checks.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## D1 · entry point and historical archive

**Files** — README.md, ROADMAP.md, REWORK_PLAN.md, AGENTS.md and proposed docs/history/REWORK_PLAN.md.

**Interfaces** — Preserve README as entry point and ROADMAP as active plan. Reuse 33ddf32. Treat the historical checkpoint as evidence requiring reconciliation.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// Documentation acceptance predicates
EXPECT_EQ(placeholderBadges, 0u);
EXPECT_EQ(unmappedHistoricalItems, 0u);
```

- [ ] Check badge workflow, clone URL, supported backends and C++23 instructions. Map every remaining historical row to a merged PR or a named open roadmap item, especially isolated asset latency, Vulkan parity and material binding.
- [ ] Move only after reconciliation. Update all inbound references, rebase historical relative paths and preserve dated scope. Avoid touching generated Doxygen output.
- [ ] Check all local link targets from the containing document, verify moved links in Git and record unresolved external links separately.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## D2 · contributor instructions

**Files** — .github/BUILD.md, .github/pull_request_template.md, .github/workflows/build.yml, Scripts/python/tests/test_workflow_matrix.py.

**Interfaces** — Retain the existing opened-only behavior and manual scopes. Treat this as verification only when guidance already matches.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// Guidance acceptance predicates
EXPECT_FALSE(pushAutomaticallyRunsChecks);
EXPECT_FALSE(excludedJobCountsAsNative);
```

- [ ] Compare workflow event types, XML upload guards and job names with guide and template. Verify the template distinguishes skipped tests, smoke and performance measurements. Correct drift only.
- [ ] Use V1 quick checks. Review a skipped Editor example and a successful full job separately. No empty PR for unchanged guidance.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.

## D3 · index and link integrity

**Files** — docs/README.md, docs/superpowers/plans/2026-12-31-execution-index.md, Mixture/THREADING.md, Tests/GRAPHICS.md, Tests/Benchmarks/watcher-shutdown.md.

**Interfaces** — Extend 4634aa6. Keep the operational guides beside the code. Track only explicitly named new documents under ignored docs/. Assertion examples here describe review predicates, not new C++ test targets.

- [ ] Add or replay the named regression cases. Record the baseline before changing behavior.

```cpp
// Link acceptance predicates
EXPECT_EQ(missingTargets, 0u);
EXPECT_EQ(indexedPlans, 7u);
```

- [ ] Link the seven plans, both architecture specs and benchmark evidence. Check relative links and anchor destinations. Verify git ls-files includes new pages and excludes generated content.
- [ ] Run `git diff --cached --check` and inspect the staged path list. Keep the user’s untracked .clang-tidy out of these commits.
- [ ] Run the common gates, review the staged diff and commit this slice separately. Attach the evidence to its PR.
