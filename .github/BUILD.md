# Build checks

Build stays manual during the rework. Dispatch from the branch containing
the changes. A second dispatch on that branch cancels its predecessor.

```sh
gh workflow run build.yml --ref codex/rework-integration -f scope=quick
gh workflow run build.yml --ref codex/rework-integration -f scope=tests -f platform=ubuntu-24.04
gh workflow run build.yml --ref codex/rework-integration -f scope=full -f platform=all
```

Choose one command. Every run starts with Python tests and actionlint.
Native jobs generate projects, build Release Tests and publish Google Test
XML. Full runs also compile the editor. Verify presentation separately with
the [hardware checks](../Tests/GRAPHICS.md).

## Required checks

On December 16, 2026 the master ruleset required all three GitHub Actions
contexts below on an up-to-date branch. Preserve these names across runner
image upgrades. Each is emitted by the corresponding native build.

| Required context | Runner |
| --- | --- |
| Build on ubuntu-latest | ubuntu-24.04 |
| Build on windows-latest | windows-2022 |
| Build on macos-latest | macos-latest |

A quick run or single-platform run cannot satisfy all three. Check the rules
again before changing triggers. Check that the run SHA matches the current
head of the PR.

```sh
gh api repos/BusinessDirt/Mixture/rules/branches/master
gh run view RUN_ID --json headSha,jobs
```

## Reactivation

The [isolated failure probe](https://github.com/BusinessDirt/Mixture/actions/runs/49888423221)
failed at Test setup utilities and skipped native work. Its deliberately
failing test never entered the integration branch.

Before switching to the proposed fast PR workflow, record cold and warm
successes with the same workflow revision. Coordinate a ruleset change to
require **Setup tests and workflow lint** and **Build on ubuntu-latest**.
Keep all three native checks if all three contexts remain required. Avoid
placeholder jobs for omitted platforms.

When ready, enable pull requests targeting master and a weekly schedule.
Select Tests on Ubuntu for PRs after the ruleset change and Full on all
platforms for scheduled runs. Keep manual scopes. Verify a failing PR is
blocked and a new commit cancels its previous run before closing CI-4.

## Manual results on December 16, 2026

| Scope | Revision | Native job time | Result |
| --- | --- | --- | --- |
| [Full matrix](https://github.com/BusinessDirt/Mixture/actions/runs/49887757036) | 3e82169 | macOS 8m52s, Linux 12m00s | Both passed. Windows failed linking Flecs. |
| [Windows full retry](https://github.com/BusinessDirt/Mixture/actions/runs/49889653189) | 44ea9e6 |  | Static linking fixed. Tests exited before writing XML with a restored SDK. |
| [Windows full with SDK installation](https://github.com/BusinessDirt/Mixture/actions/runs/49892245328) | fd23802 | 8m50s | Tests and editor passed. The previous failure produced no native diagnostic, so the exact runtime cause is unconfirmed. |
| [Ubuntu Tests cold](https://github.com/BusinessDirt/Mixture/actions/runs/49888650218) | 5528274 | 13m21s | Passed. Fast job took 7s. |
| [Ubuntu Tests warm](https://github.com/BusinessDirt/Mixture/actions/runs/49892156562) | 2998407 | 1m43s | Passed. Only this guide changed between the two Ubuntu runs. |

The later Windows installer change also changes the workflow hash in the
Linux compiler cache key. Expect a cold compile on first use. Check all
platforms together on the final PR SHA before reactivation.
