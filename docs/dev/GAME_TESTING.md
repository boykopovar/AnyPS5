# App testing

Running an app is a big effort for the community: a legally dumped title, a suitable machine, hours of setup, often a PR build, and time spent watching it run. Many runs end early with a crash or a stall. Every run is still useful, so this page asks for as much information as possible from each one. A failed run with a complete log helps as much as a successful one.

For user options see [USAGE](../user/USAGE.md); for internals see [ARCHITECTURE](ARCHITECTURE.md).

Before rebasing a branch used for testing, save its tip as a local ref or record its hash. Run
`python3 tools/rebase_verify.py <old> <new>` before collecting results on the rebased tip. The verifier defaults
to the first available ref among `upstream/main`, `origin/main` and `main`. Pass `--onto <ref>` if you rebased
onto a different target. Exit status 1 lists differences to review. Status 2 means the comparison could not run.

## Before a run

- Build `main` or the PR head in a clean worktree. With `BUILD_TESTING=OFF`, build the `libs` target explicitly. With `BUILD_TESTING=ON`, the default build includes it. If a new test breaks the build, `cmake --build build --target libs relinker` is enough to convert and run a title.
- In the worktree, run `python3 tools/check_main_sync.py --fetch` on Linux or `py -3 tools/check_main_sync.py --fetch` on Windows. The command reports whether the branch is in step with upstream `main`.
  With `--fetch`, the tool fetches from `upstream` if it exists, then falls back to `origin` if there is no
  `upstream` remote. With neither remote configured, it fetches nothing and can use a stale local `main`.
  If `origin` is your fork or the project remote has another name, pass `--base <project-remote>/main`
  with `--fetch` to update and check that remote's main branch.
  Add `--strict` to reject a branch that is behind the base even when the test merge is clean.
  A conflict or a strict-mode rejection exits with status 1. Use `--json` to inspect the counts in scripts.
- Pass `eboot.bin` directly to the relinker. The executable and each bundled `.prx` can be either ELF or fSELF.
  - Linux: `relinker --registry src/eboot.bin app.elf`
  - Windows: `relinker --windows --registry src/eboot.bin app.exe`. Without `--windows` the output is an ELF file whatever its name, and Windows refuses to start it (exit code 216, "not compatible with the version of Windows").
  - macOS: `relinker --macos --registry --to-rosetta src/eboot.bin app` on Apple silicon with Rosetta. Use `--to-intel` on Intel Macs. `tools/title_run.py` selects these flags for local smoke runs when the build contains the macOS runtime libraries.
  - To inspect segment offsets or extract a standalone ELF from fSELF, optionally run `python3 tools/unwrap_self.py eboot.bin eboot.elf --verbose`.
- A dump whose `app0` holds `ampr_assets.index` and `ampr_assets-*.pak` was repacked for [ampr_emu](https://github.com/drakmor/ampr_emu): the packed files were removed from `app0`, and only ampr_emu reads the packs. Restore them first with ampr_emu's `tools/ampr_pack.py unpack --index app0/ampr_assets.index --output <dir>` and copy the files missing from `app0`. Without them a Unity title stops at start-up on the missing `Media/Resources/unity default resources`.
- Convert every module the title loads from its own folders (`sce_module/`, `Media/Modules/`, `Media/Plugins/`). Unity titles need `--module-dir Media/Modules --module-dir Media/Plugins`. The relinker writes each converted module as `<name>.guest.prx` into `app0/` beside the output, in the module's own folder, and lists it in the `Arrange the files like this` tree it prints. Keep the original `.prx` next to it.
- `libs/` holds only AnyPS5's own libraries, from `build/core/libs/libs` (not `unpatched/`). An app module placed there fails to load (error 193 on Windows). A self-built `libs/` on Windows also needs `libgcc_s_seh-1.dll`, `libstdc++-6.dll` and `libwinpthread-1.dll` from the toolchain's `mingw64/bin`, or every library fails with error 126 ([USAGE](../user/USAGE.md#runtime-layout)).
- Run `tools/import_audit.py` on the registries. Exit code 1 means an import or a needed library is missing; the report also lists `stub` imports, which throw when called, and `--strict-stubs` makes them fail the audit too.
  `tools/audit_dump.py <app0> --relinker <relinker> --libs build/core/libs/libs` (`--windows` on Windows, `--to-intel` on an Intel host) does the
  unwrapping, the conversion with `--registry` and the audit in one step, from every module folder above and `.prx`
  files beside `eboot.bin`, into a temporary directory (or `--work <dir>`), reading the dump only. `--trap-sdk-syscall-stubs`
  and `--function-symbol-roots` pass the relinker options of the same name, for a title converted with them.
  Use a dedicated `--work` directory. The audit clears its `source/` and `output/` subdirectories before reuse.
  Save a machine-readable result with `--json` using a path outside the dump and those generated directories.
  Exit status 1 means the audit found unresolved imports, symbol mismatches or missing dependencies. Exit status 2 means it
  could not complete an input, staging, conversion or audit operation. Check stderr before using a saved report.
- Run one title at a time. Titles share the GPU and the controller file. Some titles start a second process (Peace Walker's `mgspw.mgspw.elf`) that can outlive a time cap on the first: check that every process of the previous run is gone.

## Launch

Linux:

```sh
APS5_PROFILE_DRAW=1 APS5_PROFILE_GPU=1 APS5_LOG_TIMESTAMPS=1 \
APS5_PAD_INPUT_FILE=/tmp/anyps5-pad \
setarch x86_64 -R timeout 600 ./app.elf > run.log 2>&1; echo "exit=$?"
```

Windows PowerShell:

```powershell
$env:APS5_PROFILE_DRAW = '1'
$env:APS5_PAD_INPUT_FILE = "$PWD\pad.txt"
cmd /c '.\app.exe > run.log 2>&1'
"exit=$LASTEXITCODE"
```

- On Windows PowerShell 5.1, `*>` writes the log as UTF-16 and wraps the first stderr line in an error record, so `grep` can't read it; let `cmd` do the redirection, as above. `$LASTEXITCODE` still carries the exit code.
- `APS5_PROFILE_DRAW=1` prints `[present]` lines every 10 s. Without it a working title looks frozen.
- `APS5_NO_PAD_INPUT=1` ignores keyboard and mouse, so a stray press doesn't move a measurement run.
- `setarch x86_64 -R` (Linux only) turns off address randomisation so addresses match between runs.
- On Windows, a `--windows-gui` build started without a console writes its output to `anyps5.log` beside the executable, replacing the previous run's file.
- Some homebrew reopen stdout and stderr into their own storage before `main`, so the title's own output, including the reason it exits, is not in `run.log`. Titles built on ps5-homebrew-ui, such as CD Player (PPSA98427), Afterglow (PPSA47770) and Surround Sound Studio (PPSA99051), write `download0/hui/dev/app.log` beside the executable and keep the previous run's log as `app.prev.log`. Read that file before reporting a hang or a silent exit.
- On Windows the title needs a signed-in desktop. Started from an SSH session (session 0) it has no usable window. Start it inside the user's session instead, for example with a scheduled task that runs interactively. A newly created task does not start on battery power by default and fails silently; allow that in its settings.

## Check the GPU and the caches

- **GPU:** copy the GPU from the log's `Selected GPU name=` line. Without presentation support AnyPS5 can select a software renderer: under Xvfb (no DRI3) that is llvmpipe, without an error, and the title still runs. Set `ANYPS5_GPU` to part of the expected device name; the start then fails if that device can't be used. For headless Linux runs on a real GPU, Weston headless with the GL renderer plus Xwayland provides DRI3.
- **Caches:** first and later runs can differ a lot. On a slow GPU a first frame took minutes with empty caches and seconds on the next run. Two caches matter:
  - AnyPS5's `shader_cache/` beside the executable, or `ANYPS5_SHADER_CACHE_DIR`. `ANYPS5_NO_SHADER_CACHE=1` disables it.
  - The driver's own: Mesa (`MESA_SHADER_CACHE_DIR`, or `MESA_SHADER_CACHE_DISABLE=true`), AMD on Windows (`%LOCALAPPDATA%\AMD\VkCache`). Back a driver cache up instead of deleting it; it isn't AnyPS5's.

  With a multi-configuration build such as Ninja Multi-Config, Debug and Release use different
  AnyPS5 shader cache versions under the same cache root. When checking that a run reuses a warm
  cache, launch the same build configuration that warmed it. Record the build configuration with
  the cache state so other testers can reproduce the result.

  Say in the report whether the caches were empty or warm. A first run that ends in device lost (`VK_ERROR_DEVICE_LOST`) or a GPU wait timeout while large pipelines are still being built, seen on AMD, often is the cache and not a regression: run again with the caches warm and report both runs.
- **Power and display:** on a laptop, run on AC power; a run on battery can make a neutral change look like a regression. Note the display's refresh rate: a title that asks for 120 Hz output can stop at start on a 60 Hz display. Keep the display awake for long or unattended runs: a title started while it sleeps stops with `SDL_GetWindowDisplayIndex failed: Couldn't find any displays`.
- **Memory budgets:** two budgets come from the machine's memory and can change the frame rate several times over, so check them before comparing results from different machines.
  - Host imports (`APS5_HOST_IMPORT_MIB`, see [ENVIRONMENT](ENVIRONMENT.md)): the default follows the physical memory and the host heap the driver reports, so two machines with the same RAM can get different budgets. Refused imports print `[gpu] host import budget: X MiB live of Y MiB (...); N imports (M MiB) refused so far`, at most every 10 s; without such a line nothing was refused. A refused range is copied on every later use instead, and those copies can take device memory the texture caches need.
  - Texture caches (`APS5_TEXTURE_CACHE_MIB`, see [USAGE](../user/USAGE.md#texture-cache-budget)): `[gpu] sampled texture cache budget N MiB` at start and when it changes, and with `APS5_PROFILE_DRAW=1` a `[texture-cache] (10 s)` line with the evictions and the budget. Thousands of evictions per 10 s with the budget at its 2048 MiB floor mean textures are rebuilt every frame.

  Report these lines. Set either variable only for a comparison, and say so.

## Verify captured frames

A compositor or window capture can lag behind the title's rendered frames. An unchanged capture alone does not establish a hang, and an advancing present counter does not establish that the captured scene is current. Record the capture method and request/file times; compare visible animation or a scene transition before treating an image as evidence of progress or a stall.

For a native frame, use the [screenshot key](../user/USAGE.md#screenshots) or set `APS5_SCREENSHOT_TRIGGER` before launch and create a regular file at that path to request the next presented frame. The process consumes the file; recreate it for another request and use a separate path per process. `ANYPS5_SCREENSHOTS` selects the PNG directory. The trigger works with `APS5_NO_PAD_INPUT=1`, so a capture need not change the input or focus the window. A native PNG records the app's display buffer, not physical monitor scan-out.

Keep screenshot requests outside a timed comparison window: readback and PNG encoding add work. If a window capture and a native frame disagree, retain both with their times and report the uncertainty rather than using either alone to diagnose a freeze.

## What to read

| Check | Where | Meaning |
|---|---|---|
| Exit code | shell | Linux: 124 time cap, 134 uncaught exception, 139 segfault, 137 killed. Windows: the exception code, `0xc0000005` access violation, `0xc0000409` uncaught exception or `abort()` (the log ends with `FATAL: abort() (SIGABRT) on thread N`) (PowerShell shows it signed, -1073740791) |
| Last lines | `run.log` or `anyps5.log` | `terminate called`, `what()`, `presentation failed`, `ASSERT`, `FATAL:` crash report |
| Presents | `[present] N presents over 10 s` | A positive count records presents; verify visible animation or a scene transition before claiming gameplay progress |
| Memory | `[texture] N storage images (X MiB)` | Growth before a `vkAllocateMemory ... -2` error |
| Queue waits | `[packets] ... WAIT_REG_MEM_64 ...` | A queue spending the window waiting on the GPU |
| Milestones | `Level has started: <name>` | How far the title got |
| Kernel (Linux) | `dmesg \| grep app.elf` | Fault address and instruction pointer |
| System log (Windows) | Event Viewer, System | A hard hang with nothing logged shows up afterwards as Kernel-Power 41 |

## Stall, slowdown, or crash

- **Stall:** no `[present]` lines for a long time while other periodic lines keep coming. Some titles present only when the view changes, so first send one input (`tools/pad_input.py`) and check whether presents resume.
- **Slowdown:** presents per 10 s far below earlier runs of the same scene. Record the scene (save file or level), since it changes the numbers, and check power and caches first.
- **Crash on Linux:** take the `ip` from `dmesg` and its offset in the image. Repeat the run under `gdb` (launched by gdb, not attached) for registers, the faulting instructions and all thread stacks.
- **Crash on Windows:** the `FATAL: unhandled exception ...` report in the log lists the faulting `rip` (for example `app.exe+0x...`), the registers and a stack scan. `APS5_CRASH_INDIRECT_MEMORY=1` adds up to 64 bytes from each pointer in the register dump. `APS5_HANG_DUMP_SECS=<n>` (Windows and Linux) prints the crash report with every thread n seconds after start-up and then aborts the title, so set it to a time after the title has stopped. On Linux a thread that blocks the dump signal is listed with its kernel state and wait channel instead of a stack. `APS5_TRACE_EXIT=1` reports the process exit point.
- **Traces (heavy):** `APS5_TRACE_FRAMES=<n>:<m>` or `APS5_TRACE_SECONDS=<s>:<len>` writes a capture for `tools/trace_digest.py`. `python tools/trace_timeline.py capture.json.gz -o timeline.html` writes one HTML page with nested slice bars on each thread's track and a track for presents. Without `-o`, `capture.json.gz` writes `capture.json.html` beside the input. Choose separate output paths to retain both timelines. An existing output at the chosen path is replaced. Use `--from-ms` and `--to-ms` to narrow the time window, `--thread` to select threads and `--max-slices` to cap slice bars. The cap keeps the longest visible slices, measured after clipping to the window. Present markers remain visible when filtering threads. Event-loss warnings cover the selected threads over the whole capture, including losses outside the window. `python tools/trace_diff.py A.json.gz B.json.gz` compares two captures per frame: the busy and wait time of each thread, and the largest slices, with B minus A as the delta. Traces slow the title and can move the crash, so mention the trace when reporting.
  Use `--a-frames START:COUNT` and `--b-frames START:COUNT` to select the same scene in each capture.
  The zero-based start indexes complete frames in that capture, so `0:1` needs at least two present markers.
  A comparison without frame selectors also needs at least one complete frame in each capture. If it reports that
  none were recorded, collect a longer window with at least two presents before retrying.
  Slices must overlap the window by a positive duration. A slice starting at the end of the window is omitted.
  Present markers at either boundary are included, including in a zero-width time window.
  If the page reports slices left out by `--max-slices`, the longest bars across all selected threads
  get priority. The ranking uses the duration inside the window. A labeled row can lose all its bars.
  To inspect short GPU work, narrow the window and select the exact thread name, for example
  `python tools/trace_timeline.py capture.json.gz --thread gpu --from-ms 10 --to-ms 30 --max-slices 500 -o gpu.html`.
  Raising the cap can reveal omitted bars. It cannot restore events lost to a full trace buffer.
  `trace_timeline.py --width <pixels>` sets the width in pixels of the time axis of the HTML page; it defaults to 1000.
  `python tools/trace_digest.py capture.json.gz --stacks worker.collapsed.txt` adds the hottest functions of the `APS5_SAMPLE_WORKER` collapsed-stack file of the same run. `--thread NAME` keeps the tracks with that exact thread name (repeat for several); a name no track has is an error. `--frames` and `--top` set how many slowest frames and list entries are printed (5 and 10 by default). `--stacks` and `--thread` are rejected when the input is a `.jsonl` summary file.

## Measuring performance

- Measure in gameplay, not in cinematics, menus or loading screens.
- Use the title's default settings, and say so. A changed graphics mode makes a number incomparable with everyone else's.
- Measure the same spot every time: load a save, wait for the scene to settle, then measure a fixed window with no input.
- Compare builds on the same machine, alternating them (A, B, A, B), at least two runs each. Throw away a run that was disturbed (another program, a sleeping display) and say so.
- `APS5_TRACE_SUMMARY_EVERY=10` writes one line per 10 s to `aps5-summary.jsonl` without slowing the title; `tools/trace_digest.py` turns it into a table, and `tools/performance_compare.py` compares two captures ([BUILD](BUILD.md#performance-trace)). Pull requests labelled `perf` need a capture of `main` and one with the change, except `perf(tools)`, `perf(ci)` and `perf(build)`.
- `APS5_DUMP_FRAMES=<n>` with `APS5_DUMP_FRAMES_EVERY=<k>` saves frames as `frame_<index>.bmp` to check what was on screen. A second process of the same title writes to the same names and overwrites the first one's frames. While 64 MiB of frames wait to be written, the presenter waits for the
  writer, so a slow disk or `APS5_DUMP_SCALE=1` slows the title down instead of stopping it.

## Title notes

- **PlayGo:** dumps without PlayGo metadata stop at start unless `APS5_PLAYGO_UNLISTED_CHUNKS` is set (installed, absent, or a comma-separated list of installed chunk ids); report the value used.
- **UE4 titles:** keep the startup movies in place. Renaming them to skip the intro has made a level render without its 3D view, which looked like an emulator bug and wasn't.

## Input

`tools/pad_input.py` writes presses to `APS5_PAD_INPUT_FILE`; they reach the title without focusing its window. Keys sent to the window instead (for example with `SendInput` on Windows) only arrive while it has focus. Physical controllers are opened at start and when plugged in later; the log names them with `Pad: connected game controller`.

## Saves

Save data is kept under the runtime's `_sd/` folder, and save-data memory under `_sd_mem/`. Copy them into a new runtime to continue from the same point.

Make the copy after all processes of the source run have exited. Keep the source save files unchanged and use a separate writable copy for each runtime. Confirm in-game that the copied save loads and reaches the intended scene before starting a comparison.

## Reporting a result

Include, in this order:

1. The build: the `main` commit, each PR applied on top with its head, and any local change. A result from an integration branch should stay distinguishable after one of its PRs merges.
2. Title ID and content version, not only the app name.
3. Host: CPU, OS (and kernel on Linux), the GPU as the `Selected GPU name=` line names it, the driver version, AC or battery, and the display refresh rate. Start with `ANYPS5_HOST_REPORT=1` and paste the [host report](../user/USAGE.md#host-report) for the CPU, OS, GPU, driver and Vulkan items; AC or battery and the refresh rate are not in it.
4. The exact command and every `APS5_*` / `ANYPS5_*` variable, the in-game settings if they differ from the defaults, and whether the caches were empty or warm.
5. How far the title got (menu, a save, a scene) and what stopped it: the exit code and the last 200 log lines, plus the kernel line (Linux) or crash report (Windows) for a crash.
6. Presents per 10 s, and the storage-image and budget lines (`[gpu] host import budget`, `[gpu] sampled texture cache budget`, `[texture-cache]`) if memory is involved.
7. How many runs and how long each lasted. One run is an observation, not a reproduction.
8. The date of the test. Leave unknown fields empty rather than filling them from another report.

Keep AI-generated analysis separate from measured data, and say which is which.

## Grouping run reports

To see whether several runs hit the same missing function, keep each `anyps5-report.json` in its own folder.
Run this command from the repository root on Linux. On Windows, replace `python3` with `py -3`.

```sh
python3 tools/run_report_summary.py --triage first/anyps5-report.json second/anyps5-report.json
```

The JSON groups runs by title ID, content version and build identity (commit, release and modified flag).
Copies with the same run ID and matching triage evidence count once. Conflicting evidence for the same ID
stops the comparison. Within a group's `missing_functions`, `runs` counts the runs that observed the function
and `observed_calls` counts calls across those runs. Check `missing_function_coverage` before interpreting an
empty list. A run with no collection tells you nothing about which functions were missing.

## Comparing saved smoke runs

Compare two saved smoke-run summaries without a build or extracted titles. For a performance-profile run, compare the
original native artifacts described under [Clean window captures](#clean-window-captures).

```sh
python tools/title_run.py compare baseline/summary.json candidate/summary.json
```

The table groups saved outcomes by title and by cold or warm run label. A run with no recognized label appears under `unknown`. The rendering rate shows how many runs in each group reached rendering, its denominator, and its percentage; this distinguishes different success rates even when both groups have the same worst outcome. FPS samples, medians and ranges use only rendering runs with a recorded FPS. Missing titles are listed on the side where they were absent. Use `--json` to retain the outcome order and rendering counts in each group. Compare runs made on the same machine with matched content, settings and scenes.

A run of `tools/title_run.py` that writes these summaries also takes two options that `compare` does not accept. `--titles <file>` reads another title catalog in place of `tools/titles.json`, also for `--smoke`. `--note <text>` is stored as `build.note` in `summary.json`, and a smoke run also prints it on the first line of `summary.md` after the commit ID (and `(dirty)` for a modified tree), for example `--note "main + #6814"`.

## Clean window captures

Use the opt-in performance profile from an interactive terminal to produce the native evidence required by the [performance report](../../.github/ISSUE_TEMPLATE/performance.yml):

```sh
python tools/title_run.py PPSA00001 --games games --build build --profile performance --trace-seconds 30:10 --warmup-seconds 60 --seconds 120 --runs 1 --scene "Level and position, fixed camera, default settings"
```

Supply exactly one title ID and either `--trace-frames START:COUNT` or `--trace-seconds START:LENGTH`. The native window starts at presents, as described under [Performance trace](BUILD.md#performance-trace); `--seconds` is the process deadline, so allow time to reach and finish the window. Performance defaults to one capture; `--runs` requests more. Each capture has a bounded warm-up followed by a restart from the same staged work and caches, using one console for the invocation. A warm-up that crashes or requires forced termination prevents the capture. Cache-disabling settings are rejected. `--scene` records the operator's description; a restart does not prove the intended scene was reached or its shaders were warmed. Keep the scene, settings and inputs matched yourself.

This profile removes inherited and recipe tracing, profiling, dumps, sampling, capture diagnostics, pipeline statistics and `ANYPS5_LOG_FILE` from the child environment. It retains runtime options and input recipes, enables one native window, and writes to a fresh per-attempt trace directory. Smoke runs retain their existing settings, logs and screenshot classification. Performance runs default to `build/performance-runs` and are classified from the native trace and summary, independently of screenshots. `--compare`, `--json` and `--smoke` are not combined with this profile; use the existing trace digest and performance comparison tools on its original artifacts.

The launcher verifies output console handles and never tees the native output to files. Windows can allocate an owned visible console when the process has no console association; it never detaches an existing console. An inherited hidden console can prevent allocation, in which case launch the printed command in a normal interactive terminal. POSIX requires terminal file descriptors for both output streams. Titles that redirect their own output internally still need their logging checked separately. The Windows native handle test can be enabled with `ANYPS5_TEST_INTERACTIVE_CONSOLE=1` when running `tools/tests/test_performance_console.py`; it opens and releases its own console.

Each `runN/capture.json` records the capture state, original native summary, report sizes and SHA-256 hashes, operator scene description, removed instrumentation, console provenance, exit code and cleanup. Native commit and dirty state describe the loaded runtime; they are not replaced with the tool checkout's identity. The referenced native process must belong to the owned session. After metadata signals completion, the launcher closes the session and validates the original gzip and summary once. Limits are 1 MiB for the summary, 64 MiB compressed and 256 MiB decoded trace data, and two million events. Missing, malformed, duplicate, mismatched or oversized artifacts fail qualification and remain available for investigation. Original bytes are retained.

Dropped events make slice-based evidence incomplete; lost phase totals are reported separately. A complete artifact pair can therefore carry warnings and incomplete metrics. The tool does not increase trace buffers or choose a faster retry automatically. Review these states before comparing captures, and run the base and change on the same machine and scene.

When reporting a capture, distinguish the [summary's measurements](BUILD.md#performance-trace):

- Check `trace_dropped_threads` when `trace_dropped` is true. `events_lost` makes retained slice and wait inventories incomplete; `totals_full` makes that thread's phase totals incomplete. Event loss alone does not invalidate the separately accumulated phase totals. Report both states rather than treating a readable trace as complete.
- Phase totals include nested scopes and aggregate threads that can run at the same time. Do not add them to derive exclusive frame cost. `worker_busy_pct` includes waits inside its measured scopes, so it does not establish OS thread CPU utilization. Preserve these limits when naming a suspected bottleneck.

If a performance summary file holds several captures, pass `--baseline-trace` and `--candidate-trace` to
`tools/performance_compare.py` where needed. Use the exact `trace` value from each selected JSONL row.
Each trace selector must match exactly one row. For periodic summaries with an empty `trace`, select the
row with `--baseline-line` or `--candidate-line`. Line numbers start at 1 and count blank lines. Use one
selector per input.

### Numbers for a perf pull request

`tools/performance_pair.py` builds a pull request and the `main` commit it is based on, captures the same scene with both, and writes the numbers that remove the `perf numbers missing` label:

```sh
python tools/performance_pair.py PPSA00001 --games games --pull 1234 --trace-seconds 30:10 --seconds 120 --scene "Level and position, fixed camera, default settings" --out pair
```

It builds and runs the code of the pull request, so review it first. Before the build it checks the package, the window, the needed programs and files, and the terminal. The sources and builds take about 6 GB, stay under `--out` and are reused by the next run; remove one with `git worktree remove`. The build uses the options from [BUILD.md](BUILD.md); add others with `--cmake-arg`. On Windows, use a short `--out` such as `C:\pair`: the full build path is limited to 260 characters. `--builds <main> <change>` uses two finished build directories instead. In a clone of a fork, add the project repository as a remote named `upstream`.

Each build is captured `--rounds` times (default 4) with the performance profile above, starting with main, change, change, main. Bring the title to the same scene each time, or use a pad recipe. With the default of eight captures the title starts 16 times, twice for each capture. Every capture starts from an empty runtime directory, so saves of earlier runs are not there. `--saves <directory>` takes a directory that holds `_sd/` or `_sd_mem/`, such as the runtime directory of an earlier run, and starts every capture from a copy of them. The recorded start then sees what the title saved during the warm-up.

An incomplete capture is repeated once (`--retries`), and the report names it. The tool stops when it fails again, or when a capture ran another commit, had local changes, or differs from the first in its recorded configuration. Each run writes to a new `result-*` directory. Its `report.md` holds a table and one summary line of each build, and is meant to be pasted into the description. Attach `summaries.txt`, which holds every line, and the traces the tool lists. It also writes a digest of each trace. A row marked `overlap` does not show a difference. A row marked `separate` can still be chance: for two equally fast builds, each row is separate 33.3% of the time with two captures each, 10.0% with three and 2.9% with four.

## Reading a saturated benchmark interval

Inspect the same retained intervals you plan to compare for each capture. For example,
`python tools/benchmark_compare.py summarize capture.json.gz --intervals 0:1 --json`
checks only the first retained interval. Replace `0:1` with the run's `START:COUNT` selection
or omit `--intervals` if the comparison uses all retained intervals.
Check `metrics.saturated_frames` alongside `metrics.frame_ms`. For example, if the last two
values in a sorted sample of 100 frames are saturated, p50 and p90 still have recorded durations.
The p99 sample falls in the saturated tail, so p99, max and `mean_frame_ms` are `null`.

FPS still uses the frame count and elapsed wall time. Keep the saturation warning with any
reported FPS and recapture before drawing conclusions about the missing tail durations.

## External PresentMon comparisons

Use this offline comparison when builds use different renderers or cannot both emit AnyPS5 performance traces. On Windows, record the same gameplay scene for each attempt with the same PresentMon console version. With a console release that supports `--v1_metrics`, use a command such as the following, replacing `1234` with the title process ID and changing the output file for each attempt.

```powershell
.\PresentMon.exe --v1_metrics --process_id 1234 --timed 30 --terminate_after_timed --output_file baseline-1.csv
```

Keep the original UTF-8 CSVs with the capture-relative `TimeInSeconds` column and dropped rows. Choose one application, PID and swapchain per capture. `0x0` is valid for some Vulkan and OpenGL captures, where PresentMon may use a kernel event as the timestamp. Record enough data on both sides of the selected window. If the collector reports lost ETW events, buffers or presents, exclude the affected attempt. Check the scene, camera and settings yourself before counting an attempt as captured. See the [PresentMon console options](https://github.com/GameTechDev/PresentMon/blob/main/README-ConsoleApplication.md).

Create an `aps5-presentmon-series/1` JSON manifest. Replace the example SHA-256 strings with hashes of the original bytes (`Get-FileHash -Algorithm SHA256` on Windows). Record the build revisions and executable hashes for both arms. The common `context` describes the workload and host. Include display mode, refresh rate and power state in `settings`. Record `save` and `input` as SHA-256 hashes or `none` when unused.

```json
{
  "format": "aps5-presentmon-series/1",
  "presentmon_version": "<console version>",
  "duration_s": 10,
  "context": {
    "title_id": "PPSA00001", "content_version": "1.0", "scene": "Fixed camera at the save point",
    "cpu": "CPU model", "gpu": "GPU model", "driver": "Driver version", "os": "Windows build",
    "resolution": "1920x1080", "settings": "Defaults, windowed at 60 Hz, AC power", "cache_state": "warm",
    "save": "<save SHA-256>", "input": "none"
  },
  "baseline": {"renderer": "AnyPS5", "revision": "<build revision>", "executable_sha256": "<baseline SHA-256>"},
  "candidate": {"renderer": "Alternative renderer", "revision": "<build revision>", "executable_sha256": "<candidate SHA-256>"},
  "runs": [
    {"id": "a1", "arm": "baseline", "status": "captured", "capture": "baseline-1.csv", "sha256": "<CSV SHA-256>",
     "application": "title.exe", "pid": 1234, "swapchain": "0x0", "start_s": 5},
    {"id": "b1", "arm": "candidate", "status": "captured", "capture": "candidate-1.csv", "sha256": "<CSV SHA-256>",
     "application": "title.exe", "pid": 5678, "swapchain": "0x0", "start_s": 6}
  ]
}
```

Use paths relative to the manifest and list attempts in alternating arm order. For repeated measurements, add more pairs with different CSVs and IDs. For an unsuccessful or disturbed attempt, keep its `id` and `arm` with `status` set to `failed` or `excluded` and a `reason`. An incomplete pair stays in the report. To measure repeatability, use the same build identity for both arms and record independent attempts.

```sh
python tools/benchmark_compare.py compare-presentmon series.json --sha256 MANIFEST_SHA256
```

Add `--json` for a machine-readable report. Each run counts application presents in `[start_s, start_s + duration_s)`, including rows marked dropped. The report counts those rows separately and gives median and nearest-rank p99 for intervals with both presents inside the window. Check the attempt results and paired changes together. The hashes verify the manifest and CSV bytes. Build identity, host, save, input and scene are operator declarations. Use the native trace workflow above for the project's performance report requirements.

## Frame-interval tails and A/A2/B visual triplet gate

`tools/performance_compare.py` accepts optional flags for tail/hitch summaries and a local-tile visual regression gate alongside two `aps5-summary.jsonl` captures:

```sh
python3 tools/performance_compare.py base.jsonl cand.jsonl \
  --frame-intervals-base base-frame-timing.log \
  --frame-intervals-candidate cand-frame-timing.log \
  --visual-triplet base-a.bmp base-a2.bmp cand-b.bmp \
  --tile-size 16
```

- **Flags:** `--frame-intervals-base` and `--frame-intervals-candidate` (must be passed together), `--visual-triplet BASE_A BASE_A2 CANDIDATE_B`, `--tile-size` (default `16`), and `--json`.
- **Interval inputs:** `[FrameTiming]` lines from `frame-timing.log` (reads `flip_interval_ms=<value>`, skipping lines without it such as frame 1), JSON arrays, JSON objects with `frame_intervals_ms`/`intervals_ms`/`frame_ms`/`interval_ms`/`ms` (including replay JSON with `frame_ms.each`), JSONL records (one or more lines with `frame_ms`/`interval_ms`/`ms`), or plain whitespace/comma-separated positive numbers.
  Native replay truncates `frame_ms.each` to whole milliseconds. Zero values still count as samples. If all samples are zero, 1% low FPS and hitches per minute are unavailable.
- **Image inputs:** 24-bit or 32-bit uncompressed BMP (as written by `APS5_DUMP_FRAMES` or frame replay `--frames`) or binary `P6` PPM. To capture three frames of the same moment, run the baseline build twice (`BASE_A`, `BASE_A2`) to measure run-to-run noise and the candidate build once (`CANDIDATE_B`) on the same scene, frame index, and resolution.
- **Exit codes:** `0` when the report succeeds and the visual triplet gate passes (or is omitted), `1` when `--visual-triplet` reports **FAIL**, and `2` on invalid arguments or input errors.
