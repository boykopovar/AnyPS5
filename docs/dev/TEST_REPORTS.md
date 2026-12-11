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
- **Red and green:** for a regression test, the result with the change and without it. Say which files were reverted and which were kept, and why. A red that fails to compile is not a red result: report it as not built. When the test calls an interface the change adds, a revert does not link; a red may then change only the behaviour under test, and the report names that change as a mutation, not as the behaviour of `main`.
- **Validation:** only for AGC, shader recompiler and VideoOut changes, as [AGENTS.md](../../AGENTS.md) requires: the validation layer version, the count of `Insert instance layer` lines, the count of `was not found but was requested by env var VK_INSTANCE_LAYERS` lines (must be zero), and the count of `VUID-` lines and the identifiers of any `VUID-` that `main` does not log. Equal counts alone do not show that a change adds no error, so name the comparison result.
- **Not tested:** what was not run, including platforms the author asked to leave alone.
- **Agent:** when an AI agent ran the tests, the harness and the model.

## Shape

```
<!-- anyps5-test-report 0123456789 -->
**Machine:** Windows 11 26300; CPU `<model>`; GPU RTX 3050, driver `<version>`; MSYS2 UCRT64, GCC 16.2.0
**Build:** Release, `BUILD_TESTING=ON`
**Base:** main abcdef0123
**Commands:** `ctest --test-dir build -R '^(guest_working_directory|windows_working_directory)$' -V`
**Green:** 2 passed, 0 failed, 0 skipped, 0 not run
**Red:** General.cpp reverted to main, tests kept: 2 passed, 0 failed, 0 skipped; the tests do not discriminate the change
**Not tested:** Linux, macOS, other GPUs
**Agent:** Claude Code, claude-haiku-5-5
```

## Logs

Attach the logs to the comment or to a gist, not to the repository. Quote only the lines the result depends on, and link the full log.

Redact secrets before posting anything. Tokens, passwords, API keys, and private paths can appear in command lines, environment values and log lines, and replacing the home directory does not remove them. Keep the variable names and the settings the run needs to be reproduced, write `<redacted>` in place of each secret value, and read a log in full before attaching it. Replace the home directory in every path with `~`.

## Author instructions

Before a run, read the pull request for instructions about testing: a platform the author asks to be tested, or one the author asks not to be tested. Follow them. If an instruction forbids a run, do not run and do not post a report for that platform.

## When to post

Every report costs review time. Post one when it adds what the pull request does not have yet: a new head, an OS, toolchain or GPU vendor no report covers, or a red that was missing. Read the reports already posted for the head first; a run that repeats one of them on the same kind of machine is left out.
