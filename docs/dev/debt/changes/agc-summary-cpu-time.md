# libSceAgcDriver

## add Functional

- [Summary CPU time](../../../core/libs/prx/libSceAgcDriver/Execution/src/PerformanceTrace.cpp) (libSceAgcDriver) - `process_cpu_ms_per_present` and `thread_cpu_ms_per_present` are written on Windows only; Linux and macOS summary lines have neither. The reads are `GetProcessTimes` and `GetThreadTimes`, whose resolution is the scheduler's accounting, so a short line or a thread that runs in short bursts can be off by a clock tick per thread. Threads that never bind a trace thread, such as the audio threads and the title threads that register no shader, are only in the process total. A thread counts from its binding, not from its start. A failed read leaves its field out of the line and is reported on stderr; overlay totals open no thread handles. Closes when: Linux and macOS read the same times (`clock_gettime` with `CLOCK_THREAD_CPUTIME_ID`, `thread_info`), and the untraced threads are traced or reported as one remainder. Labels: windows
