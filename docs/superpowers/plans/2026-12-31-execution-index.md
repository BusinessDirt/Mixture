# Mixture implementation queue

Planning baseline `bc7c631` on top of master `769a234`. Read the [audit](2026-12-31-roadmap.md) for historical evidence and the [roadmap](../../../ROADMAP.md) for acceptance criteria. This index supersedes the audit’s proposed new browser panel. The existing ContentBrowserPanel already browses files. The missing work is registry-backed browsing and editing.

## Seven plans

| Plan | Entry condition | Evidence to leave the track |
|---|---|---|
| [1. Asset pipeline](2026-12-31-asset-pipeline.md) | A1 contract verified before A2 and A3 | One imported GLB, reflected material and fresh-process scene round trip |
| [2. Editor authoring](2026-12-31-editor-authoring.md) | B1 alongside A2, B2 after B1 and A3 | Catalog, undo, safe moves and A4 persistence |
| [3. First playable](2026-12-31-first-playable.md) | A4 and B2 | Three isolated play sessions, physical pad and audio checks |
| [4. Runtime verification and streaming](2026-12-31-runtime-verification.md) | Reconcile #97 first | Slot retirement → graph handoffs → S1 and S2 → S3 after A4 |
| [5. Developer tooling](2026-12-31-developer-tooling.md) | Console and A3 for shaders, playable for scripting | Diagnostic recovery, explicit trust and callback isolation |
| [6. Rendering expansion](2026-12-31-rendering-expansion.md) | Playable fixture, R1 before new backends | Raster reference, Windows parity and optional per-device shadows |
| [7. Verification and documentation](2026-12-31-verification-docs.md) | Start here and repeat gates per PR | Reviewed-revision evidence, tooling coverage and working guides |

## Execution order

1. Start V1 and V2 evidence collection, verify the D1–D3 documentation changes and close the V3 compile-command gap for modified targets. Missing runners leave acceptance open. Continue independent work. No manual dispatch unless requested.
2. Verify A1, then branch A2 and B1 independently from the same integration point. Land the fixture in A2. B1 uses synthetic catalog rows until integration. Follow with A3, B2 and A4. Keep B2 persistence pending until the integrated A4 test passes.
3. Deliver Controllers, Sound, then Play mode. Capture the whole path from editor import through assigning, reopening, moving and triggering a sound. Use this milestone before scripting or advanced rendering.
4. Runtime phase 1 verification may proceed alongside authoring. Verify phase 2 only after retirement passes. Start new S1 work only after both phases and A1–A3. Exercise already-landed S2 alongside S1. S3 also requires A4. Never duplicate the original runtime plan.
5. Shader editing can begin after console and A3. Scripting runtime precedes its editor. R1 → R2 → R3 → R4 → R5 runs separately after playable. A Windows device is required for R2 and R3. Split native changes and evidence by backend.
6. At the playable retrospective, rank transform undo, prefab overrides and animation by observed authoring friction. Keep each as a separate proposal. Record the failed authoring action and a reproduction before scoping implementation. Long audio, emitters and spatial playback also remain follow-ups.

Each roadmap checkbox maps to a proposed PR. Backend-specific PRs may feed one integration PR. Keep verification-only tasks in the corresponding PR evidence if the code already passes. Branch from the current integration tip for dependent work. No direct pushes to master.

## Shared fixture ownership

Use one temporary project root per run. Proposed script `Scripts/python/PlayableFixture.py` stages the known assets and sidecars from A2 onward. Native tests open the same checked-in GLB and compare it with `Tests/include/RuntimeFixtures.hpp`. Alternate invalid inputs are mutations in temporary storage. For the editor import scenario keep the source GLB outside the project until Import Mesh runs. Use one manifest to share IDs with editor smoke runs.

| Owner | Stable identity | What later tasks may assume |
|---|---|---|
| A2 | Mesh 71, Shader 101, Texture 102 | Indexed triangle, Default.slang copy and a white pixel |
| A3 | Material 72 upgraded from A2 version 1 | Shader 101 and texture 102, named roughness override |
| A4 | Scene 73, parent 201 and child 202 | Child 202 references mesh 71 and material 72. Camera and light use separate entity IDs |
| Sound and Play | AudioClip 103 | Short generated click and a trigger action on entity 202 |

These are UUIDs in an isolated project, not AssetType numbers. Keep historical stress traces in separate roots. Reuse A2 geometry for all pixel comparisons. Exercise the actual editor command path for the end-to-end test. Never count a direct serializer call as an editor import.

## Common gates

Path shorthand in the seven plans uses H for `Mixture/include/Mixture`, M for `Mixture/src/Mixture`, E for `Editor/src`, EI for `Editor/include` and T for `Tests/src`. Braces expand to separate files. New paths are proposed. Test snippets specify expected assertions inside the named fixtures, with setup described in the task. They are not standalone executables.

- Begin with `git status -sb`. Compare Graphify’s commit with HEAD and inspect intervening changes. Preserve unrelated edits. Use one module at a time.
- Run the repository’s tool-first pass on the scoped target before manual modernization. Inspect every rewrite for ABI, ownership, lifetime and unrelated churn. Require a failing case for a defect and retain passing characterization tests for existing behavior.
- Keep public API compatibility, persisted IDs, UUIDs and handle magic. Use application-thread publication before notifications, no callbacks under registry locks, and worker shutdown before dependency destruction. Keep frame imports local and defer GPU retirement to completed slots.
- Run from the repository root. Generate projects when needed. Refresh compile commands for source or flag changes. Set `TARGET_REGEX` to an anchored path pattern for the target directory. Set `changed_sources` to a shell array of changed first-party C-family files and `units` to affected translation units including header consumers. Omit empty arrays. Verify each file has a target-correct command first.

```sh
python3 Scripts/python/Setup.py setup --yes
vendor/premake/bin/premake5 compdb
run-clang-tidy -p build -checks='-*,modernize-*' -fix "$TARGET_REGEX"
# After scoped edits
clang-format -i "${changed_sources[@]}"
clang-format --dry-run --Werror "${changed_sources[@]}"
clang-tidy -p build "${units[@]}"
python3 -m unittest discover -s Scripts/python/tests -v
python3 Scripts/python/BuildNative.py Tests
python3 Scripts/python/RunTests.py --configuration Release --output test-results/results.xml
python3 Scripts/python/BuildNative.py Editor
git diff --cached --check
```

For tests built from new files, regenerate before running the failing case. Use the Release Tests executable with `--gtest_filter='*.<case>'` for a focused run and confirm a nonzero matched count. Use the full XML command for acceptance. Run [graphics checks](../../../Tests/GRAPHICS.md) separately on each affected backend. Use the five-shader command block for Vulkan validation. Preserve output separately for each run. Report missing devices, skipped tests and unavailable tools. Document any intentional suppression with its diagnostic and rationale. No generated projects, local caches or third-party formatting changes.

## PR evidence record

Use the [template](../../../.github/pull_request_template.md) and [build guide](../../../.github/BUILD.md). Include branch and reviewed SHA, changed files, compatibility and teardown behavior, exact commands, OS and runner, compiler and SDK, GPU and driver, format and tidy coverage, Python totals, native XML totals with skips, smoke scenario and hardware artifacts. Distinguish implemented, locally verified and CI or hardware verified. Record remaining gaps. Review the staged diff and commit one conventional subject per coherent change. Never check off a roadmap item before its criteria and evidence are in the PR.
