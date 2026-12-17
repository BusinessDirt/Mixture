# Working in Mixture

These instructions apply throughout the repository. Read [ROADMAP.md](ROADMAP.md) for active milestones. Treat REWORK_PLAN.md as historical context. Keep each change focused on the requested behavior.

## Find the affected code

- Start with `git status -sb`. Preserve unrelated work. Check the current branch and base before editing.
- When Graphify is available, query `BusinessDirt/Mixture` for callers, neighboring files, affected tests and cross-module dependencies. Compare its `commitSha` with HEAD and inspect intervening changes and local edits. Confirm results in source, especially virtual overrides, platform filters and generated code. Use `rg` and Git directly when the index is missing or stale. Keep local graph exports and caches out of commits.
- Public engine interfaces live in `Mixture/include/Mixture`, implementations in `Mixture/src/Mixture` and native backends under the corresponding `Platform` directories. Keep editor interactions in `Editor` and reusable rendering and asset behavior in the engine. Opal supplies shared infrastructure.

## Preserve engine invariants

- **Rendering.** Follow `Editor/src/MainLayer.cpp` through `SceneView::Extract`, `SceneRenderer::AddPass` and the render graph. Keep scene extraction separate from command recording. Declare graph reads and writes explicitly. Cache compilation data only when valid for the current graph. Keep imported resources and callbacks local to the frame. Retire GPU resources only after the relevant frame slot completes.
- **RHI.** Review Vulkan, Metal, test doubles and existing implementations when changing an interface. Preserve source compatibility unless a migration is part of the task. Avoid new mandatory virtual methods when a safe default exists. Check shader reflection, binding stages and resource lifetime on each affected backend. Report unsupported operations and failed draws with actionable diagnostics.
- **Assets.** Trace changes through AssetFileResolver, AssetRegistry, serializers, AssetExecutor and AssetManager. Preserve UUIDs, persisted type values and handle magic across hot reload. A failed or superseded load must leave the previous resident asset usable. Serialize sidecar reads and writes under the same lock.
- **Threading.** Follow [thread ownership](Mixture/THREADING.md). Watchers report changes and workers decode CPU data. The application thread publishes uploads before notifications and owns scene mutation, UI and GPU submission. Invoke callbacks outside registry locks. Remove subscriptions on detach and join workers before destroying their dependencies.

## Coding standards

- Follow nearby conventions. In C++ use four spaces, braces on separate lines for declarations and function bodies, PascalCase for types and functions, and `m_` for member fields. Include direct dependencies. Keep `mxpch.hpp` first in translation units that use it.
- Use the configured C++20 baseline until the [Phase 1 migration](ROADMAP.md#1-c23-modernization-and-source-backlog) lands. Introduce C++23 features only with verified compiler and library support across the affected targets.
- Prefer value semantics and RAII. Use `Scope<T>` for exclusive ownership and `Ref<T>` for shared lifetime. Document borrowed pointers and views, especially across frames and asynchronous boundaries. Validate sizes, indices and narrowing conversions at input boundaries.
- Keep functions focused. Document public contracts with Doxygen, including ownership, thread affinity and failure behavior where relevant. Explain non-obvious decisions in comments. Avoid unrelated formatting changes, silent failure, new warnings and speculative abstractions.
- For bug fixes, capture the failing behavior in a regression test and fix the cause. Exercise public behavior, including legacy callers and failure paths. Prefer deterministic synchronization over sleeps. Support performance claims with comparable workloads, build settings and measurements.

## Build and verification

Run relevant checks from the repository root. Change Premake sources and project configuration when build settings change. Keep generated projects, build output, machine-specific paths and unrelated submodule changes out of commits.

| Task | Command |
| --- | --- |
| Set up dependencies and generate projects when needed | `python3 Scripts/python/Setup.py setup --yes` |
| Check Python utilities and CI planning | `python3 -m unittest discover -s Scripts/python/tests -v` |
| Lint workflows | `actionlint .github/workflows/build.yml` |
| Build native tests | `python3 Scripts/python/BuildNative.py Tests` |
| Run Release tests | `python3 Scripts/python/RunTests.py --configuration Release --output test-results/results.xml` |
| Build the editor | `python3 Scripts/python/BuildNative.py Editor` |

For rendering changes follow [graphics checks](Tests/GRAPHICS.md). Distinguish CPU tests, hardware checks and editor smoke runs. Report skipped checks and unavailable devices explicitly.

## Git and GitHub

- Never push directly to `master`. Use a focused branch such as `codex/asset-reload` based on current master. For a coordinated rework, branch each independent task from its integration branch, merge back there, then target master with the integration PR.
- Review the staged diff and run `git diff --cached --check`. Make small, coherent Conventional Commits with imperative subjects, for example `fix(assets): preserve handles across hot reload` or `test(render): cover duplicate resource names`. Keep a fix and its regression coverage together.
- Push only the intended branch. Avoid rewriting shared history. Before removing a task branch, verify its changes reached the integration branch. Leave merging and branch deletion to the requested workflow.
- Use the [PR template](.github/pull_request_template.md). Summarize behavior, affected platforms, validation and remaining risks. Link relevant issues and include measured benchmarks for performance changes. Resolve Graphify and other review threads only after checking the finding against the pushed revision and verifying the resolution.
- Opening a PR triggers quick checks and native tests on all three platforms. Later pushes do not rerun them automatically. Do not manually dispatch CI unless requested. Follow the [build guide](.github/BUILD.md) to verify the current revision, actual job steps and XML artifacts. A neutral Graphify result or excluded platform provides no native test evidence.
- Preserve the required check names `Build on ubuntu-latest`, `Build on windows-latest` and `Build on macos-latest` independently of pinned runner versions. Keep manual quick, tests and full scopes available.
