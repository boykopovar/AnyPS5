# libSceLibcInternal

## add Functional

- [clock](../../../core/libs/prx/libSceLibcInternal/Clock.cpp) (libSceLibcInternal, NID `QZP6I9ZZxpE`) converts guest `CLOCK_PROF` (id 2) from `sceKernelClockGettime` to microseconds (truncating sub-microseconds, returning -1 on failure or signed 64-bit overflow without changing success `errno`). Firmware 11.60 payload probes (#30777) measured process-wide CPU microseconds (~33-37 us across a 200 ms sleep, ~99,695 us from a ~100 ms worker while sleeping, ~99,478 us caller-busy); retail titles, other firmware, failure/overflow returns, `errno`, and signed 64-bit range past `2^31` (assumed from the prior `libc` declaration) are unverified. Host CPU accounting via `CLOCK_PROF` uses `getrusage(RUSAGE_SELF)` on POSIX and `GetProcessTimes` on Windows, with host-dependent precision.
