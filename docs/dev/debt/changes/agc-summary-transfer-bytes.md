# libSceAgcDriver

## add Functional

- [Summary transfer bytes](../../../core/libs/prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp) (libSceAgcDriver) - `transfer_bytes` counts the size of each range the driver copies or binds between guest memory and the GPU, not the bytes that cross the bus: it does not know whether a host-visible buffer sits in device or system memory, and a CPU write-back counts the compared range even where only its changed bytes are stored. `host_import_bound` is counted once per buffer upload, so a cached build reused without a new upload adds nothing. Label and DCC key stores, depth and multisample surface copies and the capture readbacks of `Recorder.cpp` are not classified. The totals are read when a line closes, so a copy recorded just before a boundary can land in the next line. Closes when: a perf capture compares the counts with a bus counter (for example `nvidia-smi dmon -s t`) on the same scene and the remaining copy sites have a reason.
