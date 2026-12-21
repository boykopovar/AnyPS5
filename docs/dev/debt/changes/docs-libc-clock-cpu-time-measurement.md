# libc

## change [clock]

- [clock](../../../core/libs/prx/libc/src/Time.cpp) (libc) - the `libc.prx` a title ships is not measured. This `clock` returns `sceKernelGetProcessTime()`, the microseconds since the process started, as that module's `clock` does (it only calls that import; read from disassembly of PPSA13934, PPSA07923 and PPSA05916), so it follows `APS5_TIME_SCALE`; without libkernel's source, as in a test that links only libc, it counts host monotonic time from the load of libc. `libSceLibcInternal.sprx` (firmware 11.60, payload process, two runs) counts the CPU time of all threads instead: a sleeping caller gains about 35 us per 200 ms, a helper busy for 100 ms adds about 99600 us while the caller sleeps, and 1000 calls take about 2 ms. A `libSceLibcInternal` export of `clock` that forwards to this one (open #19434) would differ from that module.
