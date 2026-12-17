# Build checks

Opening a PR starts Python tests and actionlint, then builds and runs
Release tests on all three platforms. Pushing more commits or reopening a
PR does not start another run. For an updated branch, dispatch tests/all
against its latest commit. Replace BRANCH with the source branch.

```sh
gh workflow run build.yml --ref BRANCH -f scope=tests -f platform=all
gh workflow run build.yml --ref BRANCH -f scope=quick
gh workflow run build.yml --ref BRANCH -f scope=tests -f platform=ubuntu-24.04
gh workflow run build.yml --ref BRANCH -f scope=full -f platform=all
```

Choose one command. Runs with the same ref, scope and platform cancel
their predecessors. Quick runs stop after workflow checks and planning.
Full runs also compile the editor. Verify presentation separately with
the [hardware checks](../Tests/GRAPHICS.md).

## Required checks

On December 16, 2026 the master ruleset required all three GitHub Actions
contexts below on an up-to-date branch. Preserve these names across runner
image upgrades. The [matrix planner](../Scripts/python/BuildMatrix.py) maps each runner to its stable name.

| Required context | Runner |
| --- | --- |
| Build on ubuntu-latest | ubuntu-24.04 |
| Build on windows-latest | windows-2022 |
| Build on macos-latest | macos-15 |

A targeted dispatch reports all three names. Excluded platforms only
write a summary and can show green without compiling. Use an all-platform
run for merge evidence. Each selected job must upload Google Test XML
after running tests, including when tests fail.

## Next PR baseline

1. Compare the PR head with the run head. For a PR event the checkout
   recorded in the job summary can be GitHub's synthetic merge commit.
   For a manual run the checkout must match the current source head.
2. Confirm quick checks passed and all three jobs executed Build Tests and
   Run Tests in the same run. Verify three test-results artifacts, each
   containing results.xml. A skipped job or missing artifact leaves the
   baseline incomplete.
3. Record the run URL, head SHA, checkout SHA and quick duration in the PR.
   Fill the table from job timings and summaries. For a non-exact cache
   hit, check the cache step log for a partial restore versus a cold build.
   Capture the first failing step and diagnostic before retrying.

```sh
gh pr view PR_NUMBER --json headRefOid
gh run view RUN_ID --json headSha,event,jobs,url
gh api repos/BusinessDirt/Mixture/actions/runs/RUN_ID/artifacts --jq '.artifacts[].name'
```

| Runner | Duration | Premake cache | Compiler cache | XML | First failure |
| --- | --- | --- | --- | --- | --- |
| ubuntu-24.04 | | | | | |
| windows-2022 | | | n/a | | |
| macos-15 | | | n/a | | |

## Manual results on December 16, 2026

| Scope | Revision | Native job time | Result |
| --- | --- | --- | --- |
| [Full matrix](https://github.com/BusinessDirt/Mixture/actions/runs/49887757036) | 3e82169 | macOS 8m52s, Linux 12m00s | Both passed. Windows failed linking Flecs. |
| [Windows full retry](https://github.com/BusinessDirt/Mixture/actions/runs/49889653189) | 44ea9e6 |  | Static linking fixed. Tests exited before writing XML with a restored SDK. |
| [Windows full with SDK installation](https://github.com/BusinessDirt/Mixture/actions/runs/49892245328) | fd23802 | 8m50s | Tests and editor passed. The previous failure produced no native diagnostic, so the exact runtime cause is unconfirmed. |
| [Ubuntu Tests cold](https://github.com/BusinessDirt/Mixture/actions/runs/49888650218) | 5528274 | 13m21s | Passed. Fast job took 7s. |
| [Ubuntu Tests warm](https://github.com/BusinessDirt/Mixture/actions/runs/49892156562) | 2998407 | 1m43s | Passed. Only this guide changed between the two Ubuntu runs. |
