# Test reports

A test report is a comment on a pull request that says what one person ran, on which machine, and what it showed. Reviewers use it to decide whether a result can be trusted and whether another machine must run it. The author's own tests go in the Tested section of the pull request; a report is for a run by someone else, or a second run on a new head.

## Marker

The first line of the comment is `<!-- anyps5-test-report <head> -->`, where `<head>` is the first ten characters of the pull request's head commit at the time of the run. A new head gets a new comment; an old report is not edited. The marker lets a search find every report for one head.

## Fields

- **Head and base:** the tested head, and the `main` commit the change was applied to.
- **Machine:** OS and version; CPU; GPU model and driver when a GPU ran the test; the runner image for CI.
- **Build:** configuration, `BUILD_TESTING`, and `ANYPS5_RELINKER_ONLY` when set.
- **Commands:** the exact command lines, with the environment variables they used.
- **Results:** counts of passed, failed, skipped and not run. Name every failing test. A skipped subcase is not a pass: name it, and say why it did not run.
- **Red and green:** for a regression test, the result with the change and without it. Say which files were reverted and which were kept, and why. A red that fails to compile is not a red result: report it as not built.
- **Validation:** only for AGC, shader recompiler and VideoOut changes, as [AGENTS.md](../../AGENTS.md) requires: the validation layer version, the count of `Insert instance layer` lines, the count of `was not found but was requested by env var VK_INSTANCE_LAYERS` lines (must be zero), and the count of `VUID-` lines compared with `main`.
- **Not tested:** what was not run, including platforms the author asked to leave alone.
- **Agent:** when an AI agent ran the tests, the harness and the model.

## Shape

```
<!-- anyps5-test-report 13a7262e51 -->
**Machine:** Windows 11 26300, RTX 3050, driver 000.000, MSYS2 UCRT64 GCC 16.2.0
**Base:** main b0fc5e837f
**Green:** guest_working_directory, windows_working_directory: 2 passed
**Red:** General.cpp reverted to main, tests kept: 2 passed; the tests do not discriminate the change
**Not tested:** Linux, macOS, other GPUs
**Agent:** Claude Code, claude-haiku-5-5
```

## Logs

Attach the logs to the comment or to a gist, not to the repository. Quote only the lines the result depends on, and link the full log. Replace the home directory in every path with `~`.

## Author instructions

Before a run, read the pull request for instructions about testing: a platform the author asks to be tested, or one the author asks not to be tested. Follow them. If an instruction forbids a run, do not run and do not post a report for that platform.
