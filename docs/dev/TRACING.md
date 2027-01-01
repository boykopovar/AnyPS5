# Tracing

Set a switch before starting the emulator. Unless noted, any value enables it. Most output goes to the emulator log or standard error. Performance captures are written to files as described in [Build](BUILD.md#performance-trace). Traces can be large and can affect timing.

## Kernel and libraries

| Switch | Output |
| --- | --- |
| `APS5_TRACE_AFFINITY` | Thread role, host thread ID, requested CPU mask and whether pinning succeeded. |
| `APS5_TRACE_AJM` | Submitted audio jobs, decoded output and unimplemented AJM calls. |
| `APS5_TRACE_APR` | APR file reads, including path, offset, size and destination, and the entries a for-each path resolution reports as not found. |
| `APS5_TRACE_AUDIOOUT` | Audio output port parameters when a port is opened; queued audio discarded after a stalled drain, host devices that do not reopen, and the fixed values port state, system state, monitor info, output configuration and mastering calls return, at the first occurrence and each power of two. |
| `APS5_TRACE_AUDIOOUT2` | AudioOut2 context and port parameters, attributes, pushes, queue polls and periodic queue summaries; the fixed values system state, speaker info, mastering and 3D latency calls return, at the first occurrence and each power of two. |
| `APS5_TRACE_CALLS` | On Windows, Linux and macOS, records calls to the imports selected by this comma-separated library list (or `all`); crash and abort reports include the last 64 calls and most-called imports. The executable must be converted with `--trace-imports`; see [Usage](../user/USAGE.md#tracing-system-library-calls). |
| `APS5_TRACE_CALLS_FILE` | With `APS5_TRACE_CALLS`, a file rewritten every 10 seconds with every traced import called so far, most called first: number of calls, library and import name. |
| `APS5_TRACE_CALLS_GRAPH_FILE` | With `APS5_TRACE_CALLS`, a versioned JSON file rewritten every 10 seconds with bounded per-import callsite counts, consumer and actual provider image names and offsets. Use `tools/runtime_call_graph.py` to summarize it. |
| `APS5_TRACE_EQUEUE` | Pending events an equeue drops past its 64-event cap, and waits whose event count is capped at 1024, at the first occurrence and each power of two. |
| `APS5_TRACE_EXIT` | Guest `exit` and `_Exit` calls and process-exit backtraces. |
| `APS5_TRACE_FIBER` | Fiber initialization, switches and returns. |
| `APS5_TRACE_MEMORY` | Direct-memory allocation, mapping and protection operations, and direct-memory and virtual queries whose `info_size` truncates the result. |
| `APS5_TRACE_PREPARATION_WAIT` | Shader preparation tasks moved to the front of the queue to satisfy a waiting caller. |
| `APS5_TRACE_SSE4A` | Each emulated SSE4A instruction once per guest instruction address (Windows). |
| `APS5_TRACE_SYNC` | Event-flag and semaphore operations and their wait and wake results. The value `ring` records semaphore operations into a memory ring of the last 65,536 operations instead of logging them one by one; the ring is written out only by the crash and abort reports, as the operation, object, name, thread, microsecond time and per-operation values of each record. `ring:<name>` narrows the records to the signals and wait ends of the semaphore of that name. |
| `APS5_TRACE_TIMERS` | Timing measurements for the host wait primitives used by the emulator. |
| `APS5_TRACE_UDS` | Universal Data System events posted to a context, and the trophy title data it cannot find. |
| `APS5_TRACE_USLEEP` | Every 2,000 `sceKernelUsleep` calls, the call sites that sleep most, with their call counts and requested delays. Calls made through `sceNetUsleep` and by the `APS5_TRACE_TIMERS` measurement on Windows are counted too, under a libSceNet or libkernel address. Guest `usleep` calls are not counted. |
| `APS5_TRACE_VIDEODEC` | Video decoder API calls and decode results. |
| `APS5_TRACE_WAITS` | Blocking waits aggregated by guest call site, including timeout counts and longest waits, every three seconds. |

To inspect a guest address in a saved `APS5_TRACE_MEMORY` log, run
`python3 tools/memory_trace_address.py <log> --address 0x... [--length <bytes>] [--limit <events>]`. It lists recorded mapping,
remapping, protection, reservation and unmapping events whose ranges overlap the query, in log order. By default it shows
the last 40 matches. Raise `--limit` to inspect earlier events, such as the mapping that preceded a later unmap. These are trace
records, not confirmation that each attempted operation succeeded; no matching event does not prove the address was
unmapped.

Use the guest virtual address for `--address`. For example, `--address 0x100000010` finds the mapping
`[memory] map direct 0x100000000+0x4000 phys=0x8000`. To find the physical offset of the queried byte,
calculate `phys + (guest address - mapping start)`. Here that gives `0x8000 + (0x100000010 - 0x100000000) = 0x8010`.
The query skips `allocate physical` and `release physical` records. Check the original log for records whose
physical ranges contain the calculated offset, especially when only part of a mapping is released.

The address query reads UTF-8 logs and logs with a UTF-16 or UTF-32 byte-order mark. It prints source line numbers
from the saved log. `--length` defaults to one byte. The range starts at `--address` and ends just before
`address + length`. For example, `--address 0x1000 --length 0x20` queries through `0x101f`, so an event starting
at `0x1020` is outside the query.

## Frame timing log

Enable `APS5_ENABLE_TIMING_LOG` at build time. The title writes `frame-timing.log` in its working directory.
From the repository root, pass the path to that log:

```sh
python3 tools/frame_timing_report.py "/path/to/title working directory/frame-timing.log" --match Driver.Draw --top 10
```


Use `--from` and `--to` for inclusive offsets in seconds from the first logged flip. Exit status 1 means the
window contains no logged flips. A window with flips can still report no stages if `--match` filters them all out.
The match is a case-sensitive substring of the stage name and limits the displayed stages. The denominator for
`ms_per_frame` and `calls_per_frame` is every logged flip in the selected time window. `us_per_call` divides that
stage's total by its call count. With `--json`, `max_ms` is the largest recorded call duration for the stage.

When a title flips on several video outputs, use `--output-handle 7` to include only lines with `output=7`.
The time window still starts at the first logged flip across all outputs. The selected flips alone contribute
to stage averages and the outlier list. Lines without an output handle remain in the default report.
A filtered JSON report identifies the chosen handle in `output`.

Use `--outliers N` to also list the N longest recorded `flip_interval_ms` values in the selected window:

```sh
python3 tools/frame_timing_report.py frame-timing.log --outliers 5 --top 3
```

Each result gives the frame, output, log line, and time since the first logged flip. The end of the interval
determines whether it falls inside the window. Records without a logged interval are skipped. The per-frame
stages are ranked by recorded total duration and respect `--match` and `--top`. These inclusive timings can
overlap. The interval measures host flip completions. With `--json`, requesting outliers adds an `outliers` array.

To inspect the stages recorded for the flip with the longest logged interval, combine the two filters:

```sh
python3 tools/frame_timing_report.py frame-timing.log --outliers 1 --match Driver.Draw --json
```

The tool ranks flips before filtering stage names. If the 80 ms record lists only waits
and the 20 ms record lists a draw, the 80 ms record still wins. Its filtered `stages` list
is empty even though the aggregate report contains `Driver.Draw`. Rerun without `--match`
to see all stages recorded for that flip. The worker can start the next frame before the
flip completes, so a draw during the interval can appear on another log line.

## GPU and memory

| Switch | Output |
| --- | --- |
| `APS5_TRACE_BIGBUF` | Each copied or written-back guest-memory range of at least 1 MiB. |
| `APS5_TRACE_BDA` | Shader memory accesses that make a program use the buffer-device-address path. |
| `APS5_TRACE_BUFFER_WRITTEN` | Guest buffer elements classified as writable or read-only after descriptor population. |
| `APS5_TRACE_CAPSYNC` | Waits for GPU writes needed by CPU accesses, including submission and range details. On Windows the trace summary line counts the same waits in `gpu_write_waits` without this switch. |
| `APS5_TRACE_CONTEXT_STATE` | PM4 context-state operations and registers written while context state is pushed. |
| `APS5_TRACE_COPY_HLE` | Pending host-side copies, their ranges, GPU batches and known writers. |
| `APS5_TRACE_DCC_KEYS` | Display and storage-image DCC key reads, writes, fills and clears, plus declared writable buffer ranges (excluding read-only ranges, BDA reach, and BDA whole-heap spans) and HLE buffer fill and copy destinations intersecting live storage-image DCC key ranges, logged as `[dcc-keys] possible writer` with compute program address, draw stage variant IDs, fill pattern, or copy program and source address, surface, key extent, buffer bounds, overlap, packet opcode and queue. |
| `APS5_TRACE_DISPATCH_CACHE` | Compute dispatch cache hits, misses and changed user-data words. |
| `APS5_TRACE_DISPATCH_IO` | Compute dispatch queue, submission serial, shader and resources; value `2` also prints small user-data buffers. |
| `APS5_TRACE_DRAW_CACHE` | Draw-cache lookups, hits, misses, and key differences, reported every ten seconds. |
| `APS5_TRACE_DRAWS` | Draw inputs and per-draw timing phases. With `APS5_PROFILE_DRAW`, also prints the detailed draw lines. |
| `APS5_TRACE_DRAW_PROGRAMS` | One line per draw listing selected shader stages, roles, code addresses and entry addresses. |
| `APS5_TRACE_FILL_COVER` | Initial fill/image coverage mismatches and refused image-layer clears. |
| `APS5_TRACE_FLUSH` | Storage images flushed to guest memory and ranges left for the CPU. Also `[flush-skip]`, whether each flush was ordered on the GPU or why not, and `[refresh-eligible]`, why a storage refresh could not be ordered. |
| `APS5_TRACE_GPU` | Queue submissions, packet execution, waits and display-buffer scanouts. |
| `APS5_TRACE_HOST_IMPORT` | Host-import mapping attempts, memory-map details, failures and retirement. |
| `APS5_TRACE_IMAGE_TABLE` | Image-table resource materialization and descriptor selection. |
| `APS5_TRACE_INDIRECT_DRAWS` | Indirect draw packets that pass the draw precheck. |
| `APS5_TRACE_LABEL` | A matching `RELEASE_MEM` when recorded, and nearby `RELEASE_MEM`, `WRITE_DATA`, `COPY_DATA`, `DMA_DATA` and `WAIT_REG_MEM` packets when executed. Set the value to the guest address in hexadecimal. |
| `APS5_TRACE_MEMTYPE` | Every 10 s on Windows, `[memtype]`: per PS5 direct-memory type, the allocated bytes and how many of them the CPU wrote, the GPU wrote, both wrote, the CPU wrote after the GPU had written the same page, the CPU may have written without proof (`cpu unproven`), and only the GPU wrote (`gpu only`), since start (physical bytes, so an alias counts once), and the written bytes outside direct memory. |
| `APS5_TRACE_LATE_LABELS` | GPU label writes observed after their waiting submission was handled. |
| `APS5_TRACE_QUERY` | Every sixteenth guest-memory page query, including cost and caller address. |
| `APS5_TRACE_RESOURCE_KEY_MISSES` | Resource-content key changes that cause draw or dispatch resource-cache misses. |
| `APS5_TRACE_SHADOW` | Unit-shadow publish, seed, eviction and retirement events; a number limits publish output. |
| `APS5_TRACE_SKIPS` | GPU operations skipped by diagnostics, with a bounded number of recompile-request dumps per reason. |
| `APS5_TRACE_STAGING` | Distinct guest-buffer ranges admitted to the write-staging window. |
| `APS5_TRACE_TEXTURES` | Sampled texture addresses, dimensions, format, tile mode, and how many of the bytes at offsets 0, 64, 128 and so on are nonzero. |
| `APS5_TRACE_UNREADABLE` | Call sites that check inaccessible guest-memory ranges or fail to read them. |
| `APS5_TRACE_UPLOAD` | Reasons storage-image data is uploaded again. |
| `APS5_TRACE_BARRIERS` | Set to a positive integer to print that many skipped barrier decisions and their ranges. |

## Windows sampling windows

To isolate a period of a run, save two snapshots of the cumulative sample file from the same running process.
Use the later snapshot as input and supply the earlier one with `--since`.

```sh
python tools/symbolize_samples.py later.collapsed.txt --libs path/to/runtime --since earlier.collapsed.txt --require-matching-window
```

`--require-matching-window` requires matching module records in both snapshots and rejects decreasing sample counters.
Take both snapshots from the same process because these checks cannot establish that the snapshots came from one run.
Add `--out window.stacks.txt` to write the symbolized stack counts for that interval. This needs collapsed-stack
input. Keep the output path separate from both sample snapshots and the runtime modules. An interval with no
new stacks produces no output file and can report `--out needs a collapsed-stack file` even with valid input.
Omit `--out` to inspect the sample count for that interval.

## Performance captures

See [Build](BUILD.md#performance-trace) for the trace format, summary fields and capture limits.

| Switch | Output |
| --- | --- |
| `APS5_TRACE_FRAMES=<start>:<count>` | Records a window of presents by zero-based frame number. |
| `APS5_TRACE_SECONDS=<start>:<length>` | Records a window of presents by elapsed seconds after the first present. Cannot be set with `APS5_TRACE_FRAMES`. |
| `APS5_TRACE_GPU_BATCH_DETAIL` | Adds `Recorder.Batch` events for opening, sealing, submitting and waiting on each batch in an event trace. Match their `batch` IDs to the `gpu` track. With `APS5_PROFILE_GPU=1`, that track also includes individual recorded program timing ranges. |
| `APS5_TRACE_SUMMARY_EVERY=<seconds>` | Writes periodic summary lines without recording trace events. Can be combined with either window switch. |
| `APS5_TRACE_EVENTS=<count>` | Sets the per-thread event-buffer capacity for a frame or seconds window (1–4,194,304; default 262,144). |
| `APS5_PROFILE_GPU_EVERY=<n>` | Times the recorder's command classes in one present of `<n>` (`[gputime]` on stderr); inside a window the `gpu` track holds the class slices of those presents' batches, and `python tools/trace_digest.py <trace>` lists their time per present with the mean batch time with and without class ranges. Not a capture switch for a performance report: the sampled presents run slower. |
| `APS5_TRACE_DIR=<path>` | Writes performance capture and summary files to this directory instead of the working directory. |
| `APS5_AB=<seconds>:<switch>[+<switch>...]` | Alternates phase A (the environment's settings) and phase B (the listed switches toggled) at flip packets within one run, each phase at least `<seconds>` long. `<n>p` in place of `<seconds>` makes each phase `<n>` flip packets long instead (at least 2): under `agc_frame_replay --repeat` with `<n>` the frames of the capture (or a multiple) and `APS5_AB_START` a multiple of the frames, every phase holds the same frames; there a phase's `begins` line comes before the `[frame-replay] pass` line of the pass that just ended, and the phase holds the passes after that line. Every phase change prints `[ab] phase A\|B <k> begins at present <n> (t <s> s)` and, `APS5_AB_SETTLE` seconds (default 2, 0 for a phase in presents, so the line comes at the phase's second flip) later, `[ab] phase A\|B <k> settled at present <n> (t <s> s)`; `t` counts from the first flip. `APS5_AB_START=<n>` starts at flip `<n>`, `APS5_AB_START=<n>s` `<n>` seconds after the first flip. Only runtime switches (`RuntimeSwitch` in `core/libs/prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp`; their rows in `docs/dev/ENVIRONMENT.md` say that `APS5_AB` can toggle them) can be listed; any other name fails the first flip. `APS5_AB=<seconds>:<arm>\|<arm>[\|...]` runs more than two arms in turn (phase `k` uses arm `k` modulo the arm count; with `APS5_AB_ROTATE` set, cycle `c` of that many phases begins with arm `c` modulo the arm count, so no arm always comes first, and the `[ab]` header says so): `A` is the environment's settings, `<name>=<switch>[+<switch>...]` defines a group that is toggled, a name defined earlier is reused, and a bare switch list is an arm too; the `[ab]` lines then carry the arm's name in place of `A` or `B`, and `tools/ab_split.py` gives every arm other than `A` its own rows. `python tools/ab_split.py <log>` prints the mean of each periodic report (`[present]`, `[gputime]`, `[draw] pipelined`, `[syncwait]`) per phase, counting only reports that lie wholly inside a settled phase, and each B phase against its neighbouring A phases (with more than two arms or a rotation, each phase of an arm against the A phases of its own cycle). |
| `APS5_VIDEOOUT_TELEMETRY_DIR=<path>` | Writes the presents and the pad changes of a run to `<path>/videoout.jsonl`; see [Usage](../user/USAGE.md#video-out-and-pad-telemetry). |

`Recorder.Batch.submit` measures the CPU call to `vkQueueSubmit`. The `semaphore_wait` suffix
marks a submission with a wait semaphore. `queue_order` marks a submission with no wait semaphore.
The GPU track needs calibrated timestamps. A batch that crosses the capture boundary can have
only some of its events in the trace.

For an event trace, repeat `--thread <name>` with exact track names to focus the digest on selected threads.
Quote a name that contains spaces. This option applies to `aps5-trace-*.json.gz` and uncompressed event traces.
Use the interval digest without a thread filter for `aps5-summary.jsonl`.

### Investigating missed frame budgets

Run `python tools/trace_digest.py capture.json.gz --budget-ms 16.667 --top 10` for a roughly 60 Hz target.
Use the target interval for the scene. Add `--json` for the same data under `diagnostics`.
This requires event timestamps. Summary intervals alone cannot show which scopes overlapped.

1. **Find bursts of slow frames.** Consecutive positive-length frames strictly over budget form a run.
   Runs are ranked by the sum of their excess milliseconds. Use the start time to locate the burst in
   `tools/trace_timeline.py`. The last present needs an end marker or matching summary to count as a frame.
2. **Compare exclusive costs.** Each thread assigns each instant to its most recently started active slice,
   with shorter slices winning equal starts. A child of an active wait inherits wait status.
   The two means include frames where that scope did no recorded work. The delta subtracts the within-budget
   mean from the over-budget mean. If one group is empty, the report ranks by the available mean and leaves
   the delta blank. Different threads can overlap, so their costs need not sum to frame duration.
3. **Check parallel work.** The concurrency table partitions elapsed time by budget group, number of
   non-waiting CPU tracks with open slices and presence of GPU slices. Nested GPU ranges count once.
4. **Inspect waits.** Each exclusive wait is split into time overlapping GPU activity, time with only other
   CPU work and time with neither recorded. Coincidence alone cannot identify what woke a thread.
5. **Follow recorder batches.** Across the capture, match each unique GPU batch ID to the end of the last
   CPU slice carrying that ID. The signed gap is GPU start minus CPU end. The digest ranks nonnegative gaps
   (`gaps`, largest first) separately from negative ones (`negative_gaps`, most negative first).
   Each list gets its own `--top` limit. The CPU tag is thread-local and can persist across scopes.
   `gpu_finished_before_cpu` counts negative matches where the GPU ended at or before the last tagged
   CPU slice began. Check these tags before attributing a delay to the GPU.
   A negative gap means the GPU batch started before the CPU slice ended. It may even have finished
   before that slice began. CPU slice ends are only a proxy for submission. Frame shift is the GPU frame
   index minus the CPU frame index when both timestamps fall inside known frames.
   Each ID with multiple GPU batches counts once as ambiguous, even without a CPU match. GPU-only IDs
   have exactly one GPU batch and no CPU slice. CPU-only IDs have no GPU batch. The gap table quotes
   string IDs to distinguish them from integers.

`--top` limits each ranked list. The concurrency table and counts always cover all retained data.
`--thread` filters the source tracks before analysis, so include `gpu` when studying CPU and GPU overlap.
Folded counters have no individual slice boundaries. Short folded scopes, dropped events and missing GPU
timestamps can all leave apparent gaps. See [performance tracing](BUILD.md#performance-trace) for capture limits.

### Finding the largest changes between two scenes

If the same scene begins at complete frame index 2 in the baseline and 5 in the candidate, compare
the next ten frames from each start:

```sh
python tools/trace_diff.py before.json.gz after.json.gz --a-frames 2:10 --b-frames 5:10 --top 3 --json
```

Inspect `slices` for the three largest absolute changes in milliseconds per frame. A drop from 6 ms
to 2 ms gives `delta_ms_per_frame` of -4 and ranks ahead of a 3 ms increase. A slice missing on one
side contributes zero there. Check capture losses before interpreting a missing slice as eliminated work.
Use `--top 0` to keep the frame and thread comparison with an empty slice list.

### Comparing shader work on slow presents

Capture the same scene twice and choose a frame budget in milliseconds. For example:

```sh
python tools/shader_stutter.py cold.json.gz --compare warm.json.gz --budget-ms 16.667
```

Only frames longer than the budget appear in each `slow` list. Both `slow_count_delta` and `overlap_delta_ms`
subtract the first capture from the second. Compare the frame counts too, since the overlap delta uses
totals across slow frames. Within a frame, `overlap_ms` counts overlapping shader work once. Adding the
`by_phase_ms` values can count the same time twice.

Overlap alone cannot establish what delayed a present. Standard traces lack shader identities. For per-shader
misses, supply `--jobs` and `--compare-jobs` from instrumented runs using each capture's clock. Run
`python tools/shader_stutter.py --help` for the job fields.

For example, save these instrumented records as `jobs.json` and run
`python tools/shader_stutter.py cold.json.gz --jobs jobs.json --budget-ms 16` on the matching capture.

```json
[
  {"shader":"vs0","queued_us":1000,"start_us":4000,"end_us":9000,"cache":"miss"},
  {"shader":"vs0","queued_us":10000,"start_us":10000,"end_us":10100,"cache":"hit"}
]
```

The miss waits 3 ms in the queue and runs for 5 ms, so `longest_ms.vs0` is 5. Only the part of
the execution interval inside a slow frame contributes to that frame's `by_phase_ms.job`.
The hit brings `hit_rate` to 0.5 without adding a second execution interval.

## Shader registers

`APS5_TRACE_SHADER_REGS=all` prints register snapshots for every shader. Set it to a shader code address in hexadecimal to print one shader's registers.

## Running titles repeatably

`python tools/title_run.py --games <directory> [ID ...]` relinks and runs extracted title packages found under `--games` (a directory holding `eboot.bin` and `sce_sys/param.json`) and writes `summary.json` and a fixed-format `summary.md` under `--out` (default `build/title-runs/<commit>-<time>-<unique>/`). Each title runs `--runs` times (default 2): the first with empty AnyPS5 and Mesa or NVIDIA shader caches, the next ones keeping them. AMD's Windows `VkCache` is not isolated. On Windows the title's windows open behind every other window, without focus and without being minimized, and can be brought forward from the taskbar; elsewhere run it under a virtual display if that matters. A run ends as `relink-failed`, `crashed`, `exited`, `incomplete` (still running without a summary when the observation ends before 20 s), `stalled` (no present in the last 20 s, or too few presents for a frame to be dumped), `frame-unreadable` (the last dumped frame is truncated or not a 24- or 32-bit BMP), `blank` (the last frame is one colour) or `rendering`; the first, middle and last dumped frames are kept. An incomplete observation keeps its frames but records no measured FPS in the report or comparison and has no improvement or regression rank. Short runs with a completed summary retain their usual outcome; a clean early exit remains `exited`. A screen that presents only when its view changes stops after a few presents and is reported `stalled` although the title still answers input; pressing a button through `tools/pad_input.py` with `APS5_PAD_INPUT_FILE` set tells it apart from a stuck title. `--compare <summary.json>` lists regressions, improvements and missing titles against an earlier run, limited to the IDs given when there are any. Titles are prepared in `<out>/work/<ID>/`, the same path on every run, so a firewall prompt for a title that opens a port appears once; answering Cancel does not affect the run. An invocation locks `<out>/work/<ID>.lock` for each title it runs before touching anything, and refuses to start while another invocation with the same `--out` holds one of them. Per-title relink flags, run length and environment live in `tools/titles.json`. It also compares the last run of each title that both summaries hold by numbers: the FPS of the trace summary, the `averageFps` and `frameMs` percentiles (p50, p90 and p99) of `anyps5-report.json`, the `compiled`, `failed` and `cacheHits` shader counts, and the functions in `missing.functions` and the instructions in `shaders.unsupported`, each split into only before, only now and in both. A value the report does not hold reads `not recorded` on that side; the lists are partial when `truncated` is above zero. `--json` prints that comparison as JSON instead of the table. `--smoke` runs the titles marked `"smoke": true` in `tools/titles.json` instead of named IDs: a start-up check for changes to the relinker, the module loader or libc start-up, which can break every title at second 0 (#7665). The set is DriftCheck (PPSA98766, the smallest import table), DOOM (PPSA99666), Jelly5 (PPSA99505), SymphonyStation5 (PPSA17641), PS5SX2 (PPSA99203, `--trap-sdk-syscall-stubs` and the most libc imports) and VLC (PPSA85300, `--registry`). A `--module-dir` directory among a title's relink flags is staged for the relinker like `sce_module/`, so a Unity title lists `--module-dir Media/Modules --module-dir Media/Plugins` as [GAME_TESTING.md](GAME_TESTING.md) describes. A module the executable needs from any other folder of the package is converted without an entry: the files there with a module suffix are staged, and when the relinker reports `Needed module not converted: ... add --module-dir <dir>` for one of them the title is relinked once more with those directories, which `relink.log` records as `Relinking with --module-dir <dir>`. A title's `pad` entry holds a controller timeline in the [`tools/pad_timeline.py` format](../user/INPUT_MAPPING.md#controller-timelines) (`events`, and optionally `repeat` and `gap_ms`); each run sets `APS5_PAD_INPUT_FILE` to `pad-input.txt` in the work directory and queues the timeline after both the minimum `after_s` delay (default 5 seconds) and a fresh complete port-0 controller recording sample, since commands already present on the first controller read are ignored. Each run reports `pad_queued_s`, or `null` when no timeline was queued; the log distinguishes an unmet delay from a missing fresh sample. The timeline follows wall time, not frames, so the title's path differs between runs. If another process holds the work directory or the executable being started, clearing that directory and starting the relinker or the title are retried for up to 30 s. Clearing the work directory or starting the title fails the invocation if the lock does not clear within 30 s; if a relinker launch remains locked for 30 s, that title records `relink-failed` (`incomplete` under `--profile performance`) and the invocation continues (and can exit with status 0), so scripts should check `summary.json` rather than relying on a nonzero exit status. Ctrl+C, Ctrl+Break on Windows or SIGTERM elsewhere stops the running title and every process it started, records the interrupted title and run under `cancelled` in `summary.json` (with the runs that title had finished) and in `summary.md`, and exits with status 130.

Blank-frame detection uses the min-to-max range of each RGB channel across all decoded pixels. A range of exactly 8 is blank; alpha, BMP row orientation and row padding are ignored.

Keep `--out` outside extracted packages and inputs, including configured `--content` source files, outside `<out>/work/`; the runner checks for overlapping paths and aliases before clearing work. Title selection does not exclude other discovered packages from these checks. Module directories must be relative paths inside the package (`.` is allowed). On Linux, `/proc/self/fdinfo/` must be readable, and work directories cannot cross mount boundaries.

If a title reads its packaged assets through `/hostapp`, set `"hostapp_from_app0": true` in its `--titles` entry. The runner links `hostapp` to the staged `app0` directory. Both paths see the same file overrides and writes. The extracted package stays unchanged. By default the runner leaves `hostapp` absent. On Windows, creating the directory symlink requires Developer Mode or permission to create symbolic links.

A title's `files` in `tools/titles.json` adds files to its prepared folders before each run. Each key is a path under `app0/`, `data/`, `download0/` or `_sd/`, and each value is either `{"text": ...}`, written as given, or `{"content": <path>}`, copied from the directory passed with `--content`. Content is data that cannot be committed, such as an app's own data files or a save. `_sd/` is the save-data directory beside the executable, which the work directory clearing removes before every run, so a save staged there lets a run start from a fixed point in the title instead of from its first-run menus; copy every file of the save directory, `.param` and `.blocks` included. A title whose content is missing still runs, and `summary.md` lists it under `Ran without content`. vkQuake (PPSA99010) reads `quake/pak0.pak`, which is `id1/pak0.pak` from id Software's shareware `quake106.zip` (MD5 `5906e5998fc3d896ddaf5e6a62e03abb`). Its entry also turns off ray-traced shadows: their first compute pipelines take longer to build than the title waits for the GPU (#6118). Afterglow (PPSA47770) runs with `APS5_ASYNC_PIPELINE_WORDS=1000000`: the pipeline of a 95,468-byte pixel shader, about 2.5 million SPIR-V words, takes longer to build on the draw than the title waits for the submission to retire, and the title then exits with `submission retirement failed` on every start. SudokuZen (PPSA50001) and Surround Sound Studio (PPSA99051) run with `APS5_ASYNC_PIPELINE_WORDS=100000` for the same reason: on the cold run the pipeline of their 21,652-byte pixel shader, about 337,000 SPIR-V words, is built on the draw, and both exit with `submission retirement failed` before their first present. VLC (PPSA85300) reads `vlc/testsrc2-720p.mp4`, made with `ffmpeg -f lavfi -i testsrc2=size=1280x720:rate=30 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 20 -c:v libx264 -profile:v high -pix_fmt yuv420p -c:a aac -b:a 128k -movflags +faststart testsrc2-720p.mp4`, skips its first-run setup through `prefs.txt`, and plays the clip from its library with one Cross press. Ruffle Flash (PPSA68091) reads `ruffle/testsrc2.swf`, made with `ffmpeg -f lavfi -i testsrc2=size=640x360:rate=24 -t 20 -c:v flv1 -q:v 5 -an testsrc2.swf` (Sorenson H.263 frames; ffmpeg's JPEG-frame SWF stays on its first frame in Ruffle), and plays it from its library with one Cross press; its built-in demo is an empty 18-byte SWF.

`SDL_AUDIODRIVER` is inherited and defaults to `dummy` (silent); set it to `wasapi` or another SDL driver to exercise a title's audio path.

The summary's `build` records the source checkout. Each run's `native` keeps trace `commit`/`dirty` identities and run-report `anyps5.commit`/`modified` separately. The trace summary lists each distinct `commit`/`dirty` pair once, in first-seen order. JSON types are preserved, so `false` and `0` are distinct. Repeated identities still contribute their interval metrics. Comparisons report whether this native evidence matches the clean source checkout, differs, is modified, conflicts or is unknown. Malformed and non-object summary protocol rows retain counts in `native.summary_errors` and cannot qualify as matched; valid metrics remain readable. A valid JSON scalar or array counts as a non-object protocol row when it is the exact string `aps5-bench/1`, an array beginning with that tag, or an array directly containing an object that declares that format. Other JSON scalars and arrays are ignored. Ordinary log records outside the summary protocol are ignored, including truncated records whose available top-level prefix identifies only log fields or another format. A damaged prefix still taints provenance when a complete `aps5-bench/1` format value or a legacy top-level summary field is readable; nested fields are not treated as protocol declarations. Fragments without a recognizable protocol declaration cannot be attributed to the summary protocol. Prefix inspection records an error count, never a recovered native identity. Missing identity in an older summary remains unknown while its metrics stay readable. Matching describes the runtime's compiled identity metadata; it does not attest the bytes of every loaded library.

On Windows, pass `--frame-red-zone` to opt into relinker red-zone framing (it is off by default for both smoke and performance runs). When `relink.log` reports red-zone framing counts, `summary.json` records `red_zone` (`leaves`, `unframed`, `images_without_bounds`, `skipped`, and `extra_executables` when additional executables are converted) per title. For smoke runs, `summary.md` covers titles whose final relink pass emitted `red_zone` data (titles whose final pass fails before emitting coverage data are omitted, even if an earlier relink emitted counts), reports how many completed conversions are without coverage gaps (excluding failed conversions with final-pass data as incomplete), and lists titles with gaps and their skip reasons; `--compare` includes `Red-zone unframed (main conversion)` (the main conversion including its converted guest modules, excluding `extra_executables` to avoid double-counting shared modules) when recorded on either side. If Ctrl+C interrupts a title before any run completes, any recorded coverage appears under `cancelled.red_zone` in `summary.json` (not `summary.titles`, and not in `summary.md`). Performance runs write `summary.json` only.

## CSV exports

- `tools/performance_csv.py <baseline> <candidate>` exports a performance comparison as CSV. Empty metric cells mean the value was not reported. `--require-matching-context` rejects differences in recorded configuration and machine or title metadata. Verify scene and input separately. `--spreadsheet-safe` modifies formula-like text cells for spreadsheet import.
- `tools/trace_intervals_csv.py <summary>` exports the trace interval summaries as CSV, with the MiB moved per present in total (`transfer_mib_per_present`) and by reason (`<reason>_mib_per_present`, empty for a line without `transfer_bytes`, as on Linux and macOS). `--require-complete` requires at least one interval, a consistent capture identity, no dropped events, and contiguous interval times and present numbers.
  Without this option, a file with no interval rows produces only the CSV header. Use `--require-complete` in scripts
  that need a usable capture. It requires an explicit `trace_dropped: false` in each interval.
  CSV rows follow the interval records in file order. `identity_changed` compares each row with the preceding
  interval. In the default export, `trace_dropped` is `False` when the source did not report that field.
  Use `--spreadsheet-safe` when importing the output into a spreadsheet. It changes formula-like worker and phase
  names by prefixing a tab. Keep the default output for consumers that need the original names.
- `tools/ab_split_csv.py <log> [--program P] [--class C]` exports the existing in-run A/B comparison of a log as CSV.
  Repeat `--program` with hexadecimal keys or `--class` with class names from `[gputime]`. If a truncated
  top-program list omits the selected program, the affected phase has no metric for it. Each arm's average
  uses only phases with the metric. The row is omitted if either arm has no eligible phase. Use
  `tools/ab_split.py --json` with the same selectors to inspect the per-phase metrics.
  On Windows PowerShell 5.1, capture the log through `cmd /d /c "<command> 2> run.log"`. PowerShell's own
  `2>` can write UTF-16 and wrap long report lines, which the A/B tools cannot use.

Use `--baseline-line` and `--candidate-line` to select periodic summaries whose `trace` fields are empty.
Line numbers start at 1 and count blank lines. Use one selector per input.

For a performance CSV from JSONL files with multiple captures, select the exact `trace` value for either input.
Each selector must match exactly one row. For example:

```sh
python3 tools/performance_csv.py before.jsonl after.jsonl --baseline-trace aps5-trace-before.json.gz --candidate-trace aps5-trace-after.json.gz
```

A zero baseline can yield an absolute `change` with an empty `change_pct`. If either metric value is unavailable,
both change fields are empty. Keep missing cells distinct from numeric zero when importing the report.

### Checking a present gap before exporting intervals

Run `python3 tools/trace_intervals_csv.py summary.jsonl --require-complete` before importing
a capture into a comparison sheet. If the command reports an unexpected present number, open
the two adjacent interval records in the source file. Add the earlier record's `presents` to
its `window.first_present`.

For example, a window starting at present 120 with 30 presents requires the next window to start
at 150. A start of 151 leaves one present unaccounted for even if the time boundaries touch.
The strict export exits 2 before writing CSV. Inspect the source capture for a missing interval
before using the default export to examine individual rows.

## AnyPS5 Diagnostics

### First run

Use Python 3.10 or newer from the repository root. Substitute `python3` or `py -3` for `python`
if needed. The [sample reports](../run-report-fixtures) work without a build, an app or network access.

```sh
python tools/diagnostics.py summary docs/run-report-fixtures/stop-missing-function.json --json
```

Look at `artifacts[0].outcome`. The sample aborted at `first-draw` with zero presented frames.
The high-severity finding records the stop. The medium-severity finding counts one call to
`libSceNpTrophy!sceNpTrophyCreateContext`. The top-level `status` is `complete` because the
analysis succeeded. The app's exit is a separate field.

### Desktop walkthrough

1. Run `python tools/diagnostics.py gui` with Tkinter and a display. The terminal stays occupied
   while the window is open. Wait for discovery to finish.
2. Choose **Open file** and select `docs/run-report-fixtures/stop-missing-function.json`.
   Analysis starts automatically. Use **Analyze** to reread a changed file.
3. Open **Findings**, type `libSceNpTrophy!` in **Filter** and double-click the matching row to inspect
   its evidence. Clear the filter to see the stop as well. Select `libraries` in the **Evidence**
   menu to see the recorded calls.
4. Leave **Sanitize exports** enabled and click **Copy AI Summary**. When the status reads
   **Copied JSON**, paste into a text editor and review it before sharing. This copies a short
   JSON report for the input to the clipboard. It does not send a request to an AI service.
   Use **Copy selected** for specific rows or **Export JSON** to save the result to a new file.
5. For a comparison, open `stop-none.json` as the baseline and choose **Compare file** to select
   `stop-crash.json` from the same directory. Inspect `new` and `configuration_differences`.
   These fixtures illustrate different outcomes and cannot establish a regression.

**Open folder** takes one run directory. **Compare folder** selects the second run.
**Refresh** rescans installed tools. Double-click a row in **Additional Diagnostics** to see its
details. The Evidence and Raw JSON views show up to 250,000 characters. For longer results, a
notice above the preview gives the full character count. This limit does not affect copying or
exporting. Sanitization masks common path, token, identity and environment patterns. Free text and
unknown fields may still contain personal data. Keep original logs and captures private.

### Built-in investigation guide

Run `python tools/diagnostics.py guide --compact` for an index of questions. Choose one topic
to get its checks, or pass an existing input to select topics from recorded evidence.
The guide works offline and never launches a game or executes the suggested steps.

```sh
python tools/diagnostics.py guide crash --json
python tools/diagnostics.py guide missing-function --input docs/run-report-fixtures/stop-missing-function.json
python tools/diagnostics.py guide --input docs/run-report-fixtures/killed-recovered.json --compact
python tools/diagnostics.py guide --input docs/run-report-fixtures/stop-none.json --against docs/run-report-fixtures/stop-crash.json
python tools/diagnostics.py guide performance --budget-ms 16.667 --compact
```

Read `suggested_topics` as investigation leads. A crash workflow can also cover an abort.

On Linux x86-64, C++ termination through the guest runtime prints the thread name and a
best-effort stack to stderr before aborting. An address such as `app.elf+0x…` identifies
a file offset in the relinked executable. The frame chain can end early when frame
pointers are omitted; the separate stack candidates are code addresses, not confirmed
call frames.
For example, the missing-function report has a recorded stop and a missing call. Use
`inspect_finding` for the highest-ranked finding or choose a step from
`workflows["missing-function"].steps` to inspect recorded calls. Steps are argument arrays.
Replace the whole `INPUT` or `AFTER` argument with a trusted local path and pass the array
after `python tools/diagnostics.py` without a shell. Reuse results for identical steps.
The guide does not include report messages in command arguments.

With `--input`, the guide parses the artifact. Check `status` and `errors` first. Exit 7 carries
partial evidence, as in the recovered example. `--top` limits finding references and errors
to five each by default. Check `findings_omitted` and `errors_omitted` before treating a list
as exhaustive. `--against` checks both inputs using the comparison rules below.
`unavailable` lists absent sections and optional budget support. The guide only adds a frame
budget to suggested commands when the installed digest supports it. Use `guide --full` for all
workflows. The topic index and static workflows need no input files.

### Check capture settings and inspect evidence

In the desktop window, open a report, choose a topic or keep **auto**, then select **Guide**.
Read the proposed checks and missing evidence. Choose a section and select **View evidence**.
The original report remains available. To check the recording fields without launching anything,
select **Check setup** or run `python tools/diagnostics.py readiness --exe PATH --output NEW_DIRECTORY`.
This checks the capture window, directory and permissions, and reports free space.
Only an actual recording can confirm runtime support.

### Choose an investigation

For automation, run `python tools/diagnostics.py capabilities --compact` once per checkout.
Start with `summary` and select a narrower command below. Replace `INPUT` with a quoted path.
Each row gives arguments to append to `python tools/diagnostics.py`.

| Question | Arguments | Evidence to check |
|---|---|---|
| Why did startup stop or the app crash? | `findings INPUT --severity high` | Stop reason and source, then the last log and stack |
| Which functions were reached? | `analyze INPUT --section libraries` | Run report call counts or runtime graph providers |
| Which frames were slow? | `analyze INPUT --section frames --top 5` | Frame intervals, spikes and optional budget data |
| Which threads were active or waiting? | `analyze INPUT --section cpu` or `analyze INPUT --section waits` | Recorded scopes, folded time and longest waits |
| Is GPU timing available? | `analyze INPUT --section gpu` | Recorded tracks, batches and command classes |
| What mapped this address? | `analyze INPUT --address 0x1000 --length 64` | Mapping log records overlapping the byte range |
| Did audio output stall? | `analyze INPUT --section audio` | Explicit AudioOut log messages and line numbers |
| Is evidence missing? | `analyze INPUT --section quality` | Loss, warnings and unavailable measurements |
| What changed between runs? | `compare BEFORE AFTER` | Comparability, configuration differences and deltas |

Use `doctor --json` to inspect installed integrations, `discover --compact` for tool metadata and
`list --additional --json` for tools awaiting integration.

### Follow a stop from a report to source

```sh
python tools/diagnostics.py findings docs/run-report-fixtures/stop-missing-function.json --severity high --compact
python tools/diagnostics.py analyze docs/run-report-fixtures/stop-missing-function.json --section libraries --json
```

Match the stop message to the library and name. Check the provider, export registration, current
implementation and open PRs. A historical source location can identify the reporting site rather
than the function to change. For a real failure, reproduce it and verify the fix with a focused test.

This Python example handles partial results and fetches one finding by its reported ID.
Run it from the repository root. Change the input to `killed-recovered.json` to exercise exit 7.

```python
import json
import subprocess
import sys

path = "docs/run-report-fixtures/stop-missing-function.json"

def query(command, *options):
    result = subprocess.run(
        [sys.executable, "tools/diagnostics.py", command, path, "--compact", *options],
        capture_output=True, text=True, encoding="utf-8", timeout=60
    )
    if not result.stdout:
        raise RuntimeError(result.stderr)
    report = json.loads(result.stdout)
    if report["schema_version"] != 1 or result.returncode not in (0, 7):
        raise RuntimeError(report["errors"])
    return report

summary = query("summary")
print(summary["status"], summary["errors"], summary["omitted"])
for artifact in summary["artifacts"]:
    print(artifact["artifact"], artifact["quality"])
for finding in summary["findings"]:
    if finding["severity"] == "high":
        print(query("findings", "--finding", finding["id"])["findings"])
        break
```

### Investigate frame time and compare runs

Use a trace with presentation events. Substitute the actual file and thread names. Check
`capabilities` for `budget` before requesting a budget. A 60 FPS target allows about 16.667 ms
per frame and a 30 FPS target about 33.333 ms.

```sh
python tools/diagnostics.py summary capture.json.gz --compact
python tools/diagnostics.py analyze capture.json.gz --budget-ms 16.667 --section frames --top 5
python tools/diagnostics.py analyze capture.json.gz --section cpu --thread presenter
python tools/diagnostics.py timeline capture.json.gz --output timeline.html
python tools/diagnostics.py compare before after --json
```

Inspect waits and GPU activity over the same interval before attributing a delay to a scope.
Use the same scene and machine for both captures. Check the recorded configuration and loss
before interpreting deltas. For a speed claim, include the [required evidence](../../CONTRIBUTING.md)
from `tools/trace_digest.py` on main and the change.

### Compare report collections

Use a dedicated directory of AnyPS5 run reports. Start with one fixture in PowerShell.

```powershell
$sample = 'docs/run-report-fixtures/stop-missing-function.json'
$archive = Join-Path $env:TEMP ("diagnostics-" + [guid]::NewGuid() + ".json")
$result = python tools/diagnostics.py aggregate $sample --full --output $archive | ConvertFrom-Json
$result.groups | Format-Table
python tools/diagnostics.py evidence $archive --group $result.groups[0].group
python tools/diagnostics.py evidence $archive --finding $result.groups[0].sample
```

Replace the sample with a folder to scan JSON and gzipped JSON reports recursively.
Use `--group-by function`, `library` or `finding` (includes stops) and `--rank-by titles`, `runs` or `calls`.
Inspect errors, duplicate counts and missing title IDs. Identical copies count once.
Conflicting reports for one run ID are excluded. A frequent call alone does not establish a cause.

Save the full archive outside the input folder. It includes evidence and can contain private stop messages.
Review it before sharing. Evidence reads the saved snapshot without reopening the reports.
A finding ID can match several reports with the same filename. Check the run key and content hash.
Use `--top` to increase the default ten matches. Source locations and debt links reflect the checkout
where the archive was created. Check that revision before relying on a line number.

Run `python tools/diagnostics.py history before.json middle.json after.json` with distinct runs of one title
in time order. The transitions record first observations, persistent findings and findings seen again.
A change in stage or content version, missing coverage or a partial report makes disappearances uncertain.
Check the scene, build and settings before concluding a regression or fix.

### Input and output limits

The artifact ID uses the basename within one directory. Finding IDs also include the category
and subject. Use separate directories for different runs.
Input types are trace event arrays or objects (UTF-8 JSON or gzip), native summary JSONL,
version 1 run reports, runtime call graphs and explicit memory mapping or AudioOut logs (.txt or .log). Directories scan immediate
JSON, JSONL and JSON.GZ files, excluding launcher manifests. Unrecognized inputs produce errors.
Expanded JSON documents are limited to 256 MiB. The trace parser needs memory proportional to
the expanded capture. A compact summary still parses the input. Pass `.log` and `.txt` files directly.
Use `--sanitize --output share.json` for a new sanitized JSON file and review it before sharing.

### JSON interface

Commands write one version 1 JSON document with `schema_version`, `status` and `errors`.
Exit 0 means complete, 2 invalid arguments, 3 invalid input or output, 4 missing dependency,
5 launch failure or nonzero child exit, 6 timeout or cancellation and 7 incomplete evidence.
An observed crash in a complete report can still return 0. Check status before consuming metrics.
Missing sections indicate unavailable evidence. `quality.warnings` records incomplete inputs.
`quality.unavailable` lists unsupported measurements. A missing loss count does not establish zero loss.

`artifacts` lists per-file records with kind, ID and available performance, CPU, GPU, waits,
frames, memory, libraries, metadata and additional fields. Unknown report data is retained in
metadata or additional. Raw trace events remain in the input file. Frame times are milliseconds
between recorded boundaries. Percentiles use nearest rank and average FPS uses positive intervals.
Thread busy and wait times describe recorded scopes. Missing GPU tracks, mapping events and
presentation gaps do not establish idle hardware, leaks or a hang. Audio counters require runtime
evidence. Use `--budget-ms 16.667` to call the installed digest's optional frame diagnostics.
The available hitch, overlap, phase, wait and batch results appear under `frames.diagnostics`.

Findings contain an ID, category, severity, subject, confidence, evidence, source, limitations
and suggested checks. Recorded stops and lost trace events rank high. Observed missing calls and
explicit AudioOut device or drain failures and derived budget overruns rank medium. Neither proves causality. Repeated missing calls aggregate
by library and name. Normal output defaults to ten rows per list (`--top`). Summary keeps at most three.
`omitted` records list truncation by path. Digest rankings can already be shortened upstream.
Inspect `quality.rankings_at_limit` for capped rankings. Use `analyze --full` for all supported
aggregates and `--compact` to reduce whitespace.

Compare one artifact per common kind and one row per summary. Changes are candidate minus
baseline. Percentages are null for a zero or missing baseline. Configuration differences make
results incomparable. Matching metadata still needs independent checks of scene, machine,
cache, capture settings and duration. A missing finding is only an observation about this input.

### Recording

```sh
python tools/diagnostics.py capture --exe path/to/app.exe --profile performance --delay 5 --duration 30 --timeout 120 --output captures/run1 --json
python tools/diagnostics.py capture --exe path/to/app.exe --profile frames --delay 600 --duration 120 --output captures/run2 --json
```

Use a trusted relinked executable with native trace support. The performance profile selects
seconds from first present. The frames profile selects a starting present and count.
The launcher uses the clean performance environment for its child only. It does not relink.
Supply `--cwd` to override the executable directory and repeat `--arg=VALUE` for arguments.
The GUI accepts a JSON string array. A new directory holds configuration, stdout, stderr and
native artifacts. Redirected output differs from clean console benchmarking. Allow space for logs.
The runtime closes the recording window on presents. Successful collection leaves a running
app open. Stop, Ctrl+C, timeout or creating the specified `--cancel-file` terminates the direct
child while recording. Launch the executable directly. Detached descendants are outside this control.

### Local tool discovery

Discovery statically inspects Python files in tools. Literal argument names are hints.
Additional tools stay inspection-only pending dedicated integration. A sibling
`example.diagnostic.json` for `example.py` may declare the following data.

```json
{"version":1,"description":"Inspect a trace","inputs":["trace"],"parameters":["--top"],"outputs":["json"]}
```

No command in metadata or in a capture is executed. Run the focused tests with
`python tools/tests/test_diagnostics.py`. Set `DIAGNOSTICS_GUI_TEST=1` to include the Tk test on a desktop.
