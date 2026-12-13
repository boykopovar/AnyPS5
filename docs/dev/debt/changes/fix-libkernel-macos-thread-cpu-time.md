# libkernel

## change Thread CPU time on macOS

- Thread CPU time on macOS read from another thread ([clock_gettime](../../../core/libs/prx/libkernel/Time/Time.cpp) with its CPU clock, the [CPU time of a guest thread](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp)) and [getrusage](../../../core/libs/prx/libkernel/System/src/Process.cpp) for a thread come from Mach `thread_info` in whole microseconds, up to 2 µs below the thread's own reading; `getrusage` fills only the user and system times. No documented interface reads another thread more finely (M4 Pro, macOS 26.7.3). A thread's own clock is the host `CLOCK_THREAD_CPUTIME_ID`, which there counts 24 MHz ticks as nanoseconds under Rosetta; its unit is chosen against `thread_info` once a thread has used 10 ms, microseconds are read until then, and neither unit matching throws. Intel Macs are not measured. [sceKernelGetCurrentCpu](../../../core/libs/prx/libkernel/System/src/Process.cpp) uses `pthread_cpu_number_np`
