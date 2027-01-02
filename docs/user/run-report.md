# Run report

`anyps5-report.json` is a structured summary of one run. [`run-report.schema.json`](https://github.com/boykopovar/AnyPS5/blob/main/docs/run-report.schema.json) is the single source of truth for its shape; the sample reports in [`run-report-fixtures/`](https://github.com/boykopovar/AnyPS5/tree/main/docs/run-report-fixtures) all validate against it. This is version 1. Adding a field keeps version 1; renaming or removing a field, or changing what one means, is version 2.

Print a readable summary of a report with:

```sh
python3 tools/run_report_summary.py path/to/anyps5-report.json
```

The summary includes the run result, the furthest observed stage, rendering counts, system details, and available missing-function and shader diagnostics. It says when a section was not collected or a list was truncated. The tool writes UTF-8 to stdout. It reads the local report and does not upload it.

The command exits with 0 when it prints a summary, even if the run recorded in the report failed. It exits with 2 when it cannot read or interpret the report. Use the summary's `Result` line or the JSON report's `run.exit` field to check how the app ended.

Windows PowerShell 5.1 writes UTF-16LE by default when you redirect a command with `>`. To save the summary as UTF-8, let `cmd` redirect the output.

```powershell
cmd /d /c 'python tools/run_report_summary.py "path to/anyps5-report.json" > summary.txt'
```

The file stays on your machine. Nothing is uploaded unless you share it.

The text summary previews the first five rows of each missing-function or unsupported-shader list. A message saying
there are more rows in the full report refers to entries still present in the JSON. An omitted count refers to
observations the runtime left out of the JSON.

## Triage multiple reports

Pass the report files to `--triage` to print a JSON overview without starting an app:

```sh
python3 tools/run_report_summary.py --triage run-a/anyps5-report.json run-b/anyps5-report.json
```

The version 1 `anyps5-run-triage` output includes the input count, unique runs, duplicate reports, and groups by title ID, content version, build commit, release and modification state. An unknown value stays `null`. These groups describe the supplied reports. They do not establish that the runs used identical hardware or settings.

Each group counts recorded exit types, stages and stop reasons. Its missing-function list counts the runs that observed each function and the total recorded calls. Missing-function coverage separates complete lists, partial lists and runs that did not collect the data. A recovered or incomplete run, or a run that omitted missing functions, has partial coverage when collection was on. Only a complete empty list is counted in `complete_without_observations`. An absent report contributes no evidence.

The `missing_functions` array groups by the pair of `library` and `name`. A null library stays separate
from a known library with the same function name. For example, three calls in one run and one call
in another produce `observed_calls: 4` and `runs: 2` for the same pair. Use the coverage counts
alongside these totals when comparing groups.

Copies with the same run ID and matching triage data count once. If two reports disagree about the triage data for a run, the command exits with 2 and identifies the conflicting input by its position. A report it cannot read or interpret also causes exit 2 without a partial summary. The overview omits run IDs, file paths, system details and free-form stop messages.

## Switching it off

The report is written by default. Turn it off with the launch flag `--aps5-report=off` or the environment variable `APS5_REPORT=0`. The flag wins over the environment variable, and the environment variable wins over the default (on). There is no ini setting. The flag needs an app converted with a new enough relinker; the environment variable also works with older conversions. The runtime reads the flag from the command line and does not remove it, so the app can see `--aps5-report=...` in its arguments. When the app relaunches itself, the choice is passed on through `APS5_REPORT`.

## Where it goes

`anyps5-report.json` is written next to the app's executable. If the report can't be written there, look under `reports/<run id>/` in the AnyPS5 data directory for your operating system.

- Windows uses `%LOCALAPPDATA%\AnyPS5`.
- Linux uses `$XDG_DATA_HOME/AnyPS5` when `XDG_DATA_HOME` is an absolute path, otherwise `$HOME/.local/share/AnyPS5`.
- macOS uses `~/Library/Application Support/AnyPS5`.

On a clean exit, the success message shows only the report filename. The fallback folder name is the report's `run.id`, a random string of 32 lowercase hex characters.

The report is written once, when the run ends through the guest's `exit` or `_exit`, and on Linux and macOS also when the entry returns or the host calls `std::exit`. On Windows only `exit` and `_exit` write a report: a return from the entry writes none, because exit handlers of a DLL run inside the loader lock. The Windows and macOS code and the junction test have not been run. A run that stops on an exception nothing catches (`std::terminate`), such as a call to a function that is not implemented, writes the report with exit `abort` before the terminate handler runs, or after it when the app installed its own handler. A run that is killed or crashes writes no report.

## What `anyps5.modified` means

`true` means the build's Git tree had tracked changes, unignored untracked files, or a modified submodule. A registered library built from a different commit or a modified tree also makes it `true` when library provenance is checked. `false` means the build and all checked libraries were clean and matched. The value is `null` when the build's Git state is unknown, or when an otherwise clean build can't verify a required library.

## Unknown is null

A value the runtime cannot know is `null`, never a guess. This applies to `anyps5.*`, every `game.*` and `system.*` field, the whole `system.gpu` object, `run.exitCode`, `stop.source`, and instruction details. Read null as "unknown", not as false or zero.

Every text value in the report goes through the same filter for user names, host names, addresses and account numbers. A version made of four numbers separated by dots (`1.2.3.4`) looks like an IPv4 address, so it is left out (null) rather than risk writing an address; versions of three numbers (`01.002.000`) and release tags (`v0.1.3`) are kept.

The run ID and commit are checked only against their hexadecimal patterns. The report always includes `run.id`. The build commit `anyps5.commit` can be `null`. When known, the commit has 40 hexadecimal digits in the report and the summary shows the first 12. If the commit, release and modification state are all unknown, as in `missing-metadata-gpu.json`, the summary has no `Build` line.

`game.titleId` is copied only when it matches `PPSA` or `CUSA` style (four capital letters and five digits); otherwise it is null.

## Run

The summary pairs the furthest stage with the total run time. In `stop-none.json`, `Progress: presents after 312.4 seconds` means the run lasted 312.4 seconds. The first frame was presented at 9.3 seconds (`milestones.firstPresent`), and the window used to calculate average FPS lasted 303.1 seconds (`fpsWindowSeconds`).

The same example shows `Rendering: 12580 frames, 41.50 average FPS` without a `Frame times` line. The fields `frameMs` and `longestFrameMs` are optional in version 1. The summary shows whichever measurements are available and omits the line if both fields are absent or `null`.

| Field | Meaning |
|---|---|
| `seconds` | Total elapsed time in seconds from the start of the run. |
| `stage` | The furthest milestone the runtime observed. `unknown` is the starting value. The runtime never claims `converts`: conversion happens in the converter. |
| `loads` | The entry bridge reached its startup handoff. On Windows this is after loading the startup libraries and resolving required eager imports. Imports can still load later. |
| `starts` | The entry bridge reached the call to the app's main entry point. |
| `first-draw` | The app submitted a draw or dispatch to the GPU. |
| `presents` | The GPU accepted a frame from the app for display. This does not prove the frame was visible or not black. |
| `milestones` | Seconds since start for each observed milestone. |
| `exit` | The schema accepts `clean`, `crash`, `abort` or `killed`. A non-zero exit code from the app is not automatically a crash. |
| `exitCode` | The process exit code when known, otherwise null. |
| `averageFps`, `fpsWindowSeconds` | Frames per second measured from the first presented frame to the last, and the length of that window in seconds. Both are null with fewer than two presented frames. |
| `frameMs` | Frame-time percentiles in milliseconds: `p50`, `p90` and `p99` of the intervals between presented frames, over the most recent 2,048 intervals. Null with fewer than two presented frames, or when milestones are not covered. For `n` sorted intervals, percentile `p` is the value at zero-based position `floor(p * n)`, or the last value when that position is past the end. This is the same math the optional performance trace uses. It is not nearest-rank: with 10 intervals, `p50` is the 6th value and `p90` the 10th, where nearest-rank gives the 5th and the 9th. `tools/presentmon_compare.py` reports nearest-rank, so its `p99` can be one rank lower than this one for the same frames. |
| `longestFrameMs` | The longest interval between two presented frames over the whole run, in milliseconds. A frame that stays on screen for most of the run, because the app froze or sat on a screen that does not redraw, shows here even when `averageFps` and `frameMs` look ordinary. Null with fewer than two presented frames, or when milestones are not covered. Reports from builds before this field have no `longestFrameMs`. |
| `redZone` | Red-zone framing counts read from the executable's `.rzframe` section on Windows: `leaves` (red-zone leaves found), `unframed` (leaves left unframed), and `imagesWithoutBounds` (images without `.eh_frame` bounds). Omitted on other platforms or when the executable has no `.rzframe` section. |
| `recovered` | True for a report reconstructed after the run ended without writing one. In that case the version 1 schema requires `exit` to be `killed`, `exitCode` to be `null` and `stop.reason` to be `unclean-unknown`. |
| `incomplete` | The runtime sets this flag when it drops an observation. The schema also requires it to be true for every recovered report. |

The current runtime writes no report when a run is killed or crashes. The synthetic example `killed-recovered.json` illustrates a recovered report that the version 1 schema accepts. The summary tool reads this example and prints `Result: killed` and a recovery warning.

## Run recipe

After writing `anyps5-report.json`, the runtime tries to write `anyps5-recipe.json` beside it. The recipe records `run.id`, `anyps5.commit` (the build commit, or null), `argv` (the process arguments), and `environment` (`ANYPS5_*` variables that were set when the process started and pass the name filter; values from the [settings file](USAGE.md#settings-file) are not among them, and the log names those). `configFiles` records the filename from `ANYPS5_INPUT_CONFIG` when supplied. The runtime does not discover default input mappings or per-title profiles for this list.

`input` records where the controller input came from. `recording` is `anyps5-pad.txt` when the runtime wrote the run's input beside the report (see below), otherwise null, and `recordingTruncated` is true when that file stopped at its size limit. `script`, `replay` and `record` are the file names, without folders, given in `APS5_PAD_SCRIPT`, `APS5_PAD_REPLAY` and `APS5_PAD_RECORD`, or null; `scriptLoopMs` is `APS5_PAD_SCRIPT_LOOP_MS` when a script loops. `live` is true when `APS5_PAD_INPUT_FILE` or `APS5_PAD_SCRIPT_LIVE` was set, so some input arrived while the app ran and only a recording holds it. `keyboardIgnored` is true when `APS5_NO_PAD_INPUT` was set.

When the report is on and `APS5_PAD_RECORD` is not set, the runtime keeps every change of the buttons, sticks and analog triggers the app reads from controller port 0, whatever it came from (a controller, the keyboard, a pad script or `APS5_PAD_INPUT_FILE`), and writes it as `anyps5-pad.txt` beside the report, in the format `APS5_PAD_RECORD` writes. Start the app with `APS5_PAD_REPLAY=anyps5-pad.txt` to press the same buttons at the same times from its first read of the controller. The file holds at most 4 MiB; the changes after that are left out, and the replay holds the last state kept. A run in which the app never read the controller writes no file, and an older `anyps5-pad.txt` in the folder is removed, so the file beside a report is always from that run. A run that ends without writing its report, such as a crash, writes no input file either.

Values pass through the same text filter as the report, so a path or a user name shows as `[redacted]`. A variable whose name contains `TOKEN`, `KEY`, `PASSWORD`, `PASSCODE`, `SECRET`, `CREDENTIAL`, `COOKIE`, `AUTH`, `SESSION`, `LOGIN` or `SERIAL` is never written, whatever its value. If writing the recipe fails, the report is still available.

## Stop

`stop.kind` is `none` and `stop.reason` is `guest-exit` for a run that ended through the exit path. When the host asked the app to quit first, `stop.reason` is `quit-requested`: the message is `The window was closed.` when the window was closed, and says the run was asked to quit without its window being closed when the request came another way, such as SIGTERM from `timeout`, Ctrl+C or a Quit command. A run that ended in `std::terminate` has `stop.reason` `runtime-stop`: `stop.kind` is `missing-function` with the function and its `source` when a function that is not implemented threw, otherwise `other` with the exception's text as the message. The schema lists the other kinds and reasons; this build writes only these.

## What `system` holds

`system.osVersion` is the operating system name and version (on Linux the distribution's `NAME` and `VERSION_ID` from `os-release` and the first three numbers of the kernel release, for example `Ubuntu 24.04 (kernel 5.15.153)`; whatever the vendor or the user appended to the kernel release is left out), `system.cpu` is the CPU model name (without a trailing clock speed such as ` @ 3.50GHz`), `system.ramGiB` is the installed memory in whole GiB, and `system.gpu` is the graphics device the runtime selected: `vendor` (from the PCI vendor id: `AMD`, `NVIDIA`, `Intel`, `Apple` or `Other`), `name`, `driver` (the driver's own name and version text) and `vulkan` (the API version of the device). `gpu` is set when the device is selected, so it is null in a report of a run that stopped before that. These are meant to be model and version names, and they are filtered like every other text: a string that contains your login, your home folder's name, an address, an account number, a UUID, a path, an e-mail address or a serial-number-like token is left out of the report (that field becomes null). Your host name is compared too, with one exception: in `system.osVersion` only, a host name is allowed when it equals the identifier of a public distribution from a fixed list in the source (`ubuntu`, `debian`, `fedora`, `arch`, `cachyos`, `manjaro`, `nixos` and so on) and the `ID` of the machine's `os-release` is that same entry (a machine called `cachyos` running CachyOS keeps `CachyOS`). The `ID` is text its owner can edit, so it counts only when it parses (matching quotes or none) and is on the list; `NAME` and `ID_LIKE` never count. A host named after a distribution that is not on the list, or whose `os-release` says something else, loses the OS name from `system.osVersion`. An `os-release` value with an unmatched quote is not used, and the OS version then falls back to what is left (for example `Linux (kernel 6.8.0)`). In `cpu`, `gpu.name` and `gpu.driver` every name is compared. A login is never given that allowance, so a login that equals a word of the distribution's name (`arch` on Arch Linux) makes `system.osVersion` null. Any machine string that contains your login is cleared as a whole, so a login `arc` also clears `Intel Arc`. The serial-like rule (twelve or more letters and digits with both) also drops a driver string that carries a long git hash, as development builds of Mesa do.

## Which milestones a system records

| System | `loaded`, `started` | `firstDraw`, `firstPresent` | `stage`, `framesPresented`, frame rate |
|---|---|---|---|
| Linux | never recorded | recorded | recorded |
| Windows | recorded with a recent relinker and a runtime that supports the report hook | recorded | recorded |
| macOS | recorded | recorded | recorded |

The current runtime sets `coverage.milestones` to true on every system in the table. A missing milestone can mean the run ended earlier or that the system or conversion lacks support for it. Linux and older Windows conversions can reach `first-draw` or `presents` with no `loaded` or `started`. `firstDraw` in particular is not set by compute work that is submitted and waited for on its own.

Check `coverage.milestones` before interpreting a zero in `run.framesPresented`. When coverage is false, as in `missing-metadata-gpu.json`, the stage is `unknown`, the milestones are empty and the zero is a placeholder. The summary says `Rendering: milestone data was not collected`. With coverage enabled, `zero-present.json` records a measured zero and the summary says `Rendering: 0 frames`.

## What the runtime counts

- `milestones.firstDraw` is set when a batch that carries a recorded guest draw or dispatch has been accepted by the GPU queue. A guest draw counts in either kind of batch the runtime submits; a guest compute dispatch counts only when it is recorded into the runtime's main batch (a dispatch that is submitted and waited for on its own does not set the milestone). `firstPresent` and `framesPresented` count guest display buffers that the swapchain queue accepted (a suboptimal one too); internal clears, test pixels and rejected presents are not counted. On Windows, `loaded` is recorded before running guest startup initializers or preparing the main entry's arguments. `started` is recorded immediately before passing control to that entry.
- `missing.functions` counts calls to a function the runtime does not implement. The library is the folder the stub is compiled in; a call from older code that does not say where it is made has a null library. The name is the exported name without the runtime's suffix; a name that does not fit the schema is not listed and is counted in `truncated.functions`.
- `shaders.compiled` and `failed` count compilations where they happen (once per variant); reuse of a variant, in memory or from the disk cache, counts as a cache hit.
- `shaders.compileMs` is the total wall time spent in those compilations, failed ones included, in milliseconds. `shaders.slowCompiles` counts compilations that took more than 100 ms. Both are left out when shader coverage is off. These are measured on the machine that ran the app, so compare them only on the same machine.
- `shaders.unsupported` lists instructions the recompiler could not translate, by encoding family and numeric opcode (the name is null). It also lists instructions met in shaders that were prepared and never used, so an entry does not by itself mean the run stopped on it; the stop says that.
- `shaders.imageFormats` counts guest format lookups, excluding device capability checks at startup, with the use shown as `other`, plus the formats the runtime rejected. It measures how often a format was looked up, not how many images used it. `shaders.descriptors` counts the bindings of shaders as they were prepared for a draw; the count measures use, not distinct shaders.
- `truncated` counts entries (a function, an instruction, a format, a binding kind) that were dropped, once each however many calls they made. When a hook had to give up an observation because the collector was busy, the matching count is at least 1 and the report is marked `incomplete`.
- Nothing in this list is collected, counted or scanned when the report is off.

## Graphics warnings

`graphics.warnings` counts events after which a picture can be wrong although the run goes on. Look here first when a title runs and shows something wrong. An entry is a sign, not a proof: some titles overwrite results on purpose and look right.

| `id` | What happened |
|---|---|
| `image-results-dropped` | Memory of an image was written while the image still held results of the GPU for the same block or page. The written bytes were kept and the results of that block or page were dropped. This is normal when a title overwrites all of it. Results that the runtime could compare are dropped only in the 16 bytes around a write, and those are not counted. |
| `image-destroyed-with-results` | An image was released before its results reached the app's memory. This is normal at the very end of a run. |
| `shadow-results-lost` | Results that the runtime held beside imported memory were lost when the import ended or changed. |
| `multisample-target-not-published` | A multisampled color target could not be stored to memory before the GPU read it there. |
| `write-back-failed` | A step after the end of GPU work failed, so its results can be missing in the app's memory. |
| `labels-dropped` | Recording labels that the app may wait for failed. Some of them may not have been written. |
| `occlusion-samples-lost` | Counted samples of an occlusion query were lost with discarded work. |
| `snapshot-changed` | Constants or descriptors changed after the draw or dispatch that reads them had been prepared. |
| `draw-skipped`, `dispatch-skipped` | A switch such as `APS5_SKIP_REFUSED_DRAWS`, `APS5_SKIP_REFUSED_DISPATCHES` or `APS5_SKIP_SHADER` left out a draw or dispatch. |
| `draw-not-compiled`, `dispatch-not-compiled` | A draw or dispatch was left out because its shader was still being compiled. |
| `viewport-index-ignored`, `layer-export-ignored` | A shader can select a viewport or layer that the draw does not follow. |
| `mip-dcc-keys-ignored` | Compression metadata of a mipmapped array or 3D color target is not read. |

`count` is how often it happened, and `firstSeconds` the time since the start when it happened first. The last three ids are settings: their `count` says how often the setting was decoded, not how many draws it changed. The list is empty when nothing was noted. `graphics` is missing when the app loaded no graphics library, and in reports of older builds.

## Lists, coverage and truncation

- `missing.functions[]`: `library` can be null. `calls` counts calls that reached the missing function. The first one usually ends the run, so 1 is common; this is not a list of everything unimplemented.
- When `coverage.shaders` is true, `shaders.compiled` and `failed` count compilations, excluding cache hits. In `missing-metadata-gpu.json` the summary shows `Shaders: 0 compiled, 0 failures` even though the optional fields `cacheHits`, `compileMs` and `slowCompiles` are absent. When coverage is false, both counts are zero placeholders and the summary says `Shaders: compilation data was not collected`.
- `shaders.unsupported[]` has `encoding`, `opcode` (name) and `modifiers`, each null when the failure can't be pinned to one guest instruction. An unknown numeric opcode keeps its number in `opcodeValue` with a null `opcode`.
- `shaders.imageFormats[]` and `descriptors[]` have `status` (`accepted`, `rejected` or `unknown`), `usage` and `count`. `count` counts checks, not pixels. Accepted does not prove every use works.
  - Image format `usage`: `sampled`, `storage`, `color-target`, `depth-target`, `transfer`, `other`.
  - Descriptor `usage` is the access: `read`, `write`, `atomic`, `other`.
- `coverage` says which sections the runtime collected for this run. A list can be empty because nothing happened or because this build doesn't collect it. With a section's coverage off, don't read its empty list as "nothing missing".
- `truncated` counts the entries dropped from each capped list, so a capped list never looks complete.

Lists are sorted by count, highest first. They hold at most 200 entries (`missing.functions`, `shaders.unsupported`) or 100 (`imageFormats`, `descriptors`, `graphics.warnings`); strings are at most 300 characters. The whole file is at most 65,536 bytes of UTF-8. If it would be larger, the runtime removes the last entry from the longest of the four lists with a `truncated` count (`missing.functions`, `shaders.unsupported`, `imageFormats`, `descriptors`) and increments that list's `truncated` count. This repeats until the report fits. If it still exceeds the limit with empty lists, the runtime does not write the report.

## Privacy

Only known, structured values are copied. Free-form text the runtime can't vouch for is left out (null). The file holds no usernames, home paths, hostnames, IP or MAC addresses, serial numbers, account IDs, save data or screenshots. Paths are relative to the AnyPS5 source tree.
