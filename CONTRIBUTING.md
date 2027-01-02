# Contributing

## Code

- Follow the [coding conventions](docs/dev/CONVENTIONS.md): naming, no comments except [technical debt](docs/dev/TechnicalDebt.md), Conventional Commits.
- Every `APS5_*` or `ANYPS5_*` name a pull request adds to the code has a row in [docs/dev/ENVIRONMENT.md](docs/dev/ENVIRONMENT.md). A row for a name the pull request stops reading is removed. `tools/check_conventions.py` reports a violation as `env-reference`.
- **Every exported PS5 function with `APS5_VABI` must have exactly one declaration in a header reachable through the library's `<library>.hpp`. Duplicate declarations in headers, `.cpp` files and tests are forbidden. This is checked by the Python test [`public_headers`](core/libs/tests/test_public_headers.py).**
- Every function either does exactly what it is supposed to or throws. Unimplemented exports call `NotImplemented_nid_no_patch(__func__)` (see [libSceAudioIn](core/libs/prx/libSceAudioIn/Export.cpp)). An input on which the console module itself faults or asserts calls `GuestFault_nid_no_patch(__func__)` instead; every use names that input in the pull request or in the library's [technical debt](docs/dev/TechnicalDebt.md).
- Pull requests that add or change shader instruction semantics say where they come from: measured on hardware (which GPU and what was checked, e.g. with the [hardware oracle](docs/dev/HW_ORACLE.md)) or the exact source (ISA section, LLVM, ACO or Mesa file). Reviewers check the semantics on hardware. Cases the source doesn't settle throw, and behaviour not verified on hardware is recorded in [technical debt](docs/dev/TechnicalDebt.md).
- An export's signature or behaviour taken from a title's call sites or from a library's disassembly follows [reading titles and libraries](docs/dev/REVERSE_ENGINEERING.md): a call site settles the arguments, not what the library does.
- A silent stub is allowed only when it unblocks a title and only affects the UI; add it under Silent stubs in its library's [technical debt](docs/dev/debt/) file.
- Missing imports fail at startup with a clear error; don't replace them with fallbacks that keep running.
- Implement the general behaviour of a function, not what one title happens to need.
- Don't add replacements for modules that titles ship themselves in `sce_module/`, `sce_modules/` or `prx/`: engine or middleware modules (Cohtml, FMOD, GOG Galaxy) and SDK libraries that only wrap other system libraries. The relinker converts and loads the title's own module, and a host library with the same name is left out of `DT_NEEDED`. Only system libraries, which reach the kernel or the hardware, are reimplemented in [core/libs/prx](core/libs/prx). A host copy may still exist for a wrapped library that some dumps lack entirely, like libSceNpCppWebApi: the title's own module wins whenever one is shipped, so it is only ever consulted by titles that ship nothing.
- Avoid non-standard extensions (`__attribute__`, etc.) where standard C++ is enough. Helper symbols that must not become NIDs use the `_nid_no_patch` or `_nid_no_patch_cut` suffix.
- `alignas` takes at most 8192: MinGW GCC, the Windows compiler, rejects static objects aligned above it. A larger block is aligned at run time inside a bigger buffer.
- The relinker uses only the C++20 standard library.
- Third-party code is added as a submodule under `3rdparty/` and built from source, not found on the system. With `ANYPS5_USE_SYSTEM_DEPS=ON`, SDL2, freetype, Vulkan-Headers, SPIRV-Headers, glslang and the SPIRV-Tools validator come from the distribution. `ANYPS5_ENABLE_SPIRV_TOOLS=ON` also requires the optimizer. Package resolution lives in [cmake/SystemDeps.cmake](cmake/SystemDeps.cmake) and the default build never reads the system.
- Don't add tests that only check that a symbol is exported: a missing export already fails at startup.
- Each test finishes in 30 s on the CI runners, Vulkan tests included (Linux runs them on lavapipe), counting the first run with no shader cache. ctest runs in parallel there, so a slow test competes for the cores and times out on some runs and not others. Split or shrink a test that gets close instead of raising its timeout. CI reports every test over 30 s as a warning on the pull request.

## Build and test

Toolchains are listed in the [build instructions](docs/dev/BUILD.md).

For relinker changes, use the [relinker-only build](docs/dev/BUILD.md#relinker-only) to build and test without third-party submodules, system libraries or a GPU; it adds `-DANYPS5_RELINKER_ONLY=ON` to the first command below. It also works on macOS. Changes to system libraries or shaders still need the full build and relevant runtime tests.

The full build needs the submodules (`git submodule update --init --recursive`):

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The full build requires Python 3, which builds ICU's data and runs glslang's scripts. The relinker-only build does not require it; without it some relinker tests are not registered.

Every push to `main`, including a merged pull request, automatically runs full Linux and Windows builds and tests, which include the relinker tests, using the pushed commit without contributor checks. The relinker-only build and tests run separately on macOS, for arm64 and x86_64, and the relinker-only build with the address sanitizer runs on Linux, only when the push changes a file the relinker-only build uses.

For pull requests, full Linux and Windows builds and tests run only when a collaborator with write access selects Actions > Manual build > Run workflow on `main` and enters up to 40 numbers of open pull requests targeting `main`, separated by spaces or commas; they are merged in that order and built together. A collaborator can start the same manual run from the command line, replacing `1234` with the pull request numbers:

```
gh workflow run build-manual.yml --repo boykopovar/AnyPS5 --ref main --field pr=1234
```

When a selected pull request changes a file the relinker-only build uses, the manual run also tests the relinker on macOS arm64 and x86_64 and runs the Linux address-sanitizer tests labeled `tls_function_coverage`, regardless of the author's previous contributions. The full Linux and Windows jobs run the relinker tests registered in their builds. The separate relinker-only matrix adds Linux or Windows when the corresponding full build is disabled.

When a pull request targeting `main` is opened, updated or reopened, a change to relinker inputs runs the relinker-only matrix on Linux, Windows and macOS arm64 and the Linux address-sanitizer tests if the author already has a commit or a merged pull request in `main`. Changes to `core/libs/` or other inputs to the Windows build can also trigger the Windows job. On pull requests it links selected host-only test executables, builds and runs selected `core/libs` tests and checks the libraries it built with `tools/check_emutls_imports.py`, regardless of the author's previous contributions. Its full build and test steps run on pushes and manual runs.

The file-gated register context tests run on macOS Intel in Release only and the write watch tests on macOS arm64 only on pull requests. Both also run under Rosetta on arm64 when selected on manual runs and pushes to `main`. The file-gated pipe write and edge watch tests run on macOS Intel and arm64.

Automatic build and test jobs for pull requests use a file filter. Use `paths` or `paths-ignore` on the `pull_request` trigger, or `needs: eligibility` with an `if` on the relevant eligibility output in `build.yml`. The Conventions check fails a workflow change that adds a job without one. All build jobs check out the current `main` and merge the head of each selected pull request into it with `git merge --no-ff`, so a pull request that no longer merges cleanly must be rebased first. New commits require another manual run for full builds.

With `--field full=false`, the manual run skips the full builds. The relinker-only matrix then includes Linux and Windows when selected, and other file-gated jobs can still run.

With `--field linux=false`, the manual run skips the full Linux build and adds Linux to the relinker matrix, if the pull requests change a file the relinker-only build uses. With `--field select=true`, the full jobs use changed-test selection when a saved test graph is available and the changed files do not require a full run. Both jobs still build `libs`, and the Windows job separately builds and runs the video output tests. Push builds of `main` do not use changed-test selection.

The Conventions check runs automatically for every contributor, including first-time contributors. It uses the checker from the current tip of the base branch, so rules added after a pull request was opened apply to its next run, and reads pull request Git objects without executing pull request code. The Conventions check runs on every pull request and fails when a rule on this page is broken. It accepts code comments only when the pull request also changes [technical debt](docs/dev/TechnicalDebt.md), the index or a file in `docs/dev/debt/`, and only UTF-8 text files. Run it locally before pushing; without `--base` it compares with `upstream/main`, then `origin/main`, then `main`, so a fork whose `origin/main` is behind the project is not checked against that old state:

```
python3 tools/check_conventions.py
```

To check the pull request title and description the same way before opening it, add `--title "<title>" --body <file>`, where the file holds the description written from the template. HTML comments in it, such as the hints of the template, are ignored.

### Regression tests to run for a change

A regression in these areas can give a title wrong data without a crash. When a change touches one, run its tests with the change applied and name the system and the result in `Tested`. A skipped or unregistered test is not a pass. Except for the families of [measured libraries](#branches-and-pull-requests), this is not a separate merge requirement, and it does not replace the full suite.

| Change | Tests | What they catch |
|---|---|---|
| Loose-file lookup under `/app0` and `/hostapp` | `guest_kernel_app_archive_plain` | a file found under the wrong root |
| Save data mount, commit or unmount | `guest_savedata_backup_recovery_transactions` | an uncommitted save published, or a committed one lost |
| FIOS overlay selection | `guest_fios2_overlay_reads` | bytes read from the wrong overlay |
| Pad button state | `guest_pad`, `pad_press_expiry` | a short press lost or held too long |
| AudioOut2 port buffers | `audio_out2_port_buffers` | queued samples lost or overwritten before they play |
| libSceRtc | `guest_rtc`, `guest_rtc_bounds` | wrong dates or tick order |

```
ctest --test-dir build -R "^(guest_pad|pad_press_expiry)$" --no-tests=error --output-on-failure
```

A change to a library below also replays the results measured on a PS5 for it. [Reverse engineering](docs/dev/REVERSE_ENGINEERING.md) describes the setup and the compiler DLLs that Windows needs.

| Library | Families |
|---|---|
| libc | `libc` |
| libkernel | `kernel kernelx posix` |
| libSceRtc | `rtc` |
| libSceAgc packet builders | `agc agcargs agcbuild agccmd` |
| libSceNet, libSceHttp, libSceSystemService | `nethttp` |
| libSceUserService | `userservice` |

```
cmake --build build --target library_oracle_replay libs
python3 tools/library-oracle/library_oracle.py kernel kernelx posix
```

It fails on a result that differs from the console and is not in [known.tsv](tools/library-oracle/known.tsv). Fix a new difference instead of listing it, unless the entry explains why it is intended or cannot be compared. For a listed `diff`, the reported fields and values must match the last column in order. A `*` is a wildcard within a value. Check listed cases by hand if you touch their function. Only some functions are measured, so a pass says nothing about the others. The `library_oracle` test in CTest checks only the script and does not replace this.

## Branches and pull requests

The [pull request template](.github/pull_request_template.md) is the checklist for these rules.

- One branch per topic, based on current `main`. Follow-up work goes in a new pull request, not into an open one.
- Open pull requests per author are limited by how many of theirs are merged into `main`: 1 with none merged, 20 with at least 1, no limit from 20. A pull request opened or reopened over the limit is closed automatically; reopen it once another one is merged or closed.
- Before starting, check that no open pull request already implements the same functions: `python3 tools/pr_overlap.py --names <function>...` checks exported PS5 functions and prints whether `main` implements each export or still stubs it and which open pull requests add it or edit its body. It does not check internal functions, shared helpers or instruction opcodes; inspect candidate pull requests directly for those changes. Run `python3 tools/pr_overlap.py --branch <branch>` before opening a pull request to check file and line overlaps.
- Technical debt entries are added, changed and removed through a fragment in `docs/dev/debt/changes/`, not by editing the debt files; the format is in [technical debt](docs/dev/TechnicalDebt.md#fragments).
- Keep the branch up to date with `main` and resolve conflicts yourself; rebasing and force-pushing is fine.
- An AGC test executable and its tests are registered in `core/libs/prx/libSceAgcDriver/tests/cmake/<executable>.cmake`; the tests of an execution test in `tests/execution/` go in the fragment of its `agc_driver_<name>_tests` executable. `CMakeLists.txt` includes the fragments in sorted order, and only when `BUILD_TESTING` is on, so a fragment uses nothing another fragment defines and needs no `BUILD_TESTING` guard of its own. A pull request whose change to `libSceAgcDriver/CMakeLists.txt` conflicts after the split rebases and runs `python3 tools/agc_test_split.py resolve` during the stopped rebase, which moves its registrations to their fragments and leaves conflict markers where `main` changed the same lines.
- A new libc or libkernel test executable and its tests are registered in `core/libs/prx/libc/tests/cmake/<executable>.cmake` or `core/libs/prx/libkernel/tests/cmake/<executable>.cmake`. That library's `CMakeLists.txt` includes the fragments in sorted order after its own registrations, so a fragment can use what `CMakeLists.txt` defines but nothing another fragment defines. Tests already registered in `CMakeLists.txt` stay there.
- A pull request that conflicts with `main` and has no activity for 7 days is labeled `stale` with a reminder. It is not closed.
- An hourly job gives the `review queue` label to the oldest 30 pull requests that need no more work from their author, `unblocks title` ones first, and lists them in the review queue issue. A pull request needs more work while it is a draft, conflicts with `main`, has a `perf numbers missing` or `open PR limit` label, has a failing or unfinished check other than Intake, Labels, Eligibility, the conflict label job (`pr`) and the progress report (an `Import resolution evidence` check that only lacks a result does not count), or has a change request whose reviewer was not asked again; pushing alone does not answer a change request. A test that fails in the relinker or the Windows changed-test job is retried once, except the Windows relinker, which keeps its three attempts and so retries twice: a test that then passes leaves a `Flaky test` warning and does not fail its check, so the flake stays visible without blocking the pull request. The relinker-asan job keeps a single attempt, because a sanitizer failure that passed on a retry would hide a memory-safety finding. `python3 tools/pr_ready.py --explain <number>` prints what blocks a pull request, and `--author <login>` prints it for each open pull request of one author.
- A pull request whose merge would not change `main` is labeled `already in main` with one comment, checked hourly: GitHub's test merge has the same files as its `main` commit, and no file the pull request touches has changed in `main` since. It is not closed. Close it if it is superseded, or push what is missing.
  To preview labels on one pull request, run `python3 tools/pr_labels.py --pr N --dry-run --json`.
  The JSON lists label additions and removals. `comment_marker` is null when the script plans no comment.
- If a pull request needs another one first, say so on the checklist line (`Depends on: #N`; `none` otherwise).
- If a pull request fixes a reported issue, write `Fixes #N` on its checklist line (`none` otherwise). GitHub closes the issue on merge, and the `fix error` label is added within the hour.
- If a pull request fixes a stop or a wrong result seen on a title, name it on the checklist line with the title ID and its [Game bring-up](https://github.com/boykopovar/AnyPS5/discussions/categories/game-bring-up) discussion (`Unblocks: PPSA01325 #3232`; `none` otherwise). Reviewers review these first. Such a pull request gets the `unblocks title` label.
- For GPU changes, list each tested GPU's vendor, model, driver and OS on the checklist line. CI runs GPU tests only on lavapipe, so reviewers may ask for a run on another vendor before merging.
- Fixes a title needs go to `main` as pull requests. A Game bring-up discussion lists the open pull requests and local changes the title still needs; update the list when one is merged, closed or replaced.
- The PR overlap comment lists open pull requests that change the same lines or exports, or that say they fix the same issue; agree with their authors which one goes first and declare it with `Depends on`.
- `tools/pr_overlap.py` lists the open pull requests through the GitHub CLI, so `gh` must be on `PATH` and signed in (`gh auth login`) or given a `GH_TOKEN`. It merges them with `git merge-tree --write-tree`, which needs Git 2.38 or newer.
- Run the tests before opening the pull request and describe what was tested (OS, title or homebrew).
- A pull request that changes import resolution (`core/relinker/`, `core/libs/nid/`, `tools/import_audit.py` or `tools/nid_names.py`) merges only after `guest_import_audit` has run and passed on its current head on both Linux and Windows. The test compares what the native loader does and what the import audit reports with separate expected results, so it catches an import that fails at startup while the audit reports it as resolved. A skipped job or test does not count; a maintainer's manual run that includes the head does. Run it with `ctest --test-dir build -R "^guest_import_audit$" --no-tests=error -V` after building the current head, with `build-relinker` instead of `build` for the [relinker-only build](docs/dev/BUILD.md#relinker-only); it is registered only on x86-64 Linux and Windows with Python 3. The `Import resolution evidence` check reports it on every pull request after Build finishes: it passes when the test passed on both systems (with a warning when it needed a retry), fails when it failed, asks for action when a result is missing and is neutral when no such file changed. The newest Build with a pass or a failure decides. The larger import test matrix is advisory.
- A pull request that changes a library with [results measured on a PS5](#regression-tests-to-run-for-a-change), code that library is built from, or the measurements in `tools/library-oracle/` merges only after the families of that library have run and passed with its current head on Linux or Windows. They compare the built library with a console, so they catch a wrong return value or output that no title reports. The Windows job of Build runs every family on such a pull request, except when it only changes shared code outside `core/libs/` or `library_oracle.py`, which pins the downloaded measurements; run them yourself then. A skipped family does not count; a maintainer's manual run that includes the head does. If a family fails, fix the function. If the new result is right, explain it in `known.tsv`.
- For a new tool or a change to its workflow, say who uses it and what task it helps them complete. If the tool is new, distinguish intended users from those who have tried it. Give one example in `Tested` with the input, the command or steps and the result. Say whether you ran a title or used a shared capture or a test fixture when relevant.
- A pull request that claims a change in speed shows the summary lines of `main` and of the change, from the same machine and scene, and attaches the traces, captured as the [Performance report](.github/ISSUE_TEMPLATE/performance.yml) issue form describes. A slow scene is reported with the same form. A pull request titled `perf(...)` or `perf:` is labeled `perf`, and `perf numbers missing` until its description holds two valid summary lines with different commits. A `perf(tools)`, `perf(ci)` or `perf(build)` pull request has no title to capture, so it is labeled `perf` only and reports its own before and after timings.
- Changes to the AGC driver, the shader recompiler or VideoOut run the same focused tests on `main` and the change with `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`, `VK_LOADER_DEBUG=layer`, `ANYPS5_NO_SHADER_CACHE=1` and `ANYPS5_REQUIRE_VULKAN=1` using `ctest -V` from the same machine and GPU, confirm each log shows the loader inserting the layer (`Insert instance layer "VK_LAYER_KHRONOS_validation"`) and neither reports `was not found but was requested by env var VK_INSTANCE_LAYERS` (the test programs register no debug messenger, so the loader prints either line only with `VK_LOADER_DEBUG=layer`), confirm the change introduces no new `VUID-` validation errors compared with `main`, and name each GPU the GPU tests ran on (vendor, model, driver, OS) on the `GPUs tested` checklist line. CI runs these tests only on lavapipe, and hardware drivers fail where lavapipe and other vendors pass, so a reviewer can ask for a run on another vendor before merging. Use a validation layer at least as new as the `3rdparty/Vulkan-Headers` submodule (`VK_HEADER_VERSION` 335, i.e. layer 1.4.335 or newer); an older layer does not know the `pNext` structs the driver chains (for example `VK_KHR_shader_fma`) and logs a spurious `VUID-VkDeviceCreateInfo-pNext-pNext` that fails every GPU test.
- Investigation notes, reports, screenshots and logs go in the pull request, not in the repository. Images for documentation go in the [gist](https://gist.github.com/boykopovar/0e53f2e1426f29ecd41e3b51540b8a90) comments.
- Say whether the change was written with AI assistance. The author of the pull request is responsible for every line of it.

## Documentation

Text in the repository is dry, strict and concise. Record known gaps, unknown NIDs and signatures in [technical debt](docs/dev/TechnicalDebt.md) instead of new files. An entry states the gap first (what differs from the console, what is unverified, what throws) and describes the implemented behaviour only as far as the gap needs it. A pull request that closes a gap removes its entry, or cuts it to what is still open, instead of rewriting it to describe the corrected behaviour. An entry goes in `docs/dev/debt/<name>.md`, named after the first `core/` path it links (`<name>` for `core/libs/prx/<name>/...`, otherwise for `core/<name>/...`), under the same `###` sections as the index; entries that link neither stay in the index. A pull request whose `TechnicalDebt.md` change conflicts after the split rebases and runs `python3 tools/debt_split.py resolve` during the stopped rebase, which moves its added, edited and removed entries to their files; `python3 tools/debt_split.py split` moves entries left in the index.

A link to a Markdown file with a `#fragment` must name a heading of that file, as GitHub writes its anchor: the text of the heading in lowercase, with punctuation removed and spaces turned into hyphens. The check reports a fragment that matches no heading (`doc-anchor`) in the lines a pull request adds; it does not check fragments that were already there. A debt entry (a `- ` line in a debt file or fragment) longer than 1000 characters is reported as a warning (`debt-length`): shorten it to the gap, what is unverified, and what throws.

A comment that reports a test run on a pull request follows the [test report format](docs/dev/TEST_REPORTS.md).

## Maintainer scripts

- `python3 tools/pr_ready.py --explain 1234` checks a single pull request. Use `python3 tools/pr_ready.py --author LOGIN`
  to see the status of that author's open pull requests. Both commands report the reasons for waiting without updating
  labels or the queue issue.

- `python3 tools/rebase_verify.py <old> <new> [--onto BRANCH] [--repo REPO]` checks that a rebased branch kept its added and deleted lines, file modes, authors and commits. `--onto` names the branch the new commits sit on; by default it is `upstream/main`, then `origin/main`.
- `python3 tools/pr_labels.py (--pr N | --all) [--dry-run] [--json]` labels pull requests from their title and template fields. `--dry-run` prints the planned changes and writes nothing.
- `python3 tools/pr_unchanged.py [--dry-run]` labels open pull requests whose merge would not change `main`.
  It needs a successful GitHub test merge with a tree identical to its base. If that base is older than
  `main`, it checks that the touched paths still match. It leaves an older result unconfirmed when
  the changed-path list is empty or exceeds 100 distinct paths. Both the old and new paths of a rename count.
  `--dry-run` prints the planned changes and writes nothing.
