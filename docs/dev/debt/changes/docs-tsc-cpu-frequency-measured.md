# libkernel

## change [sceKernelGetMainSocId and sceKernelGetCpumode]

- [sceKernelGetMainSocId and sceKernelGetCpumode](../../../core/libs/prx/libkernel/System/src/Process.cpp) (libkernel) - `sceKernelGetMainSocId` returns 0 where a payload on a CFI-2014 PS5 (firmware 13.60) and on another PS5 (13.590.001) got 0x840f80: the id may differ between models, so it is not copied, and a pointer argument is ignored, as there. `sceKernelGetCpumode` returns 5 while the game CPU mode of `sceKernelSetCpumodeGame` is 1 (its start) and 1 while it is 0, as [a homebrew title measured](https://github.com/mihawk-99/PS5_ProsperoEden/blob/a0b65fe50dd48d4064e2f58fa9c8d44665478878/docs/PERFORMANCE_FINDINGS.md#L113-L114) in its title process; the CFI-2014 payload got 1. Another title only logs these (`[console] main SoC id: result=%#x out=%#x`, `cpumode %d`). Closes when: the SoC id of each console model is measured

## add Silent stubs

- [sceKernelGetCpuFrequency](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel) returns the host TSC frequency measured for `sceKernelGetTscFrequency`, where a payload process on a CFI-2014 PS5 (firmware 13.60) got 800000000. A payload process on a PS5 (firmware 13.590.001, model not recorded) got 3200000000 in two runs, while `sceKernelGetTscFrequency` and `machdep.tsc_freq` both gave 1596300174, and `rdtsc` advanced 1596301737 to 1596307347 ticks in each of six 1 s `CLOCK_MONOTONIC` windows. So the console does not return its TSC rate from `sceKernelGetCpuFrequency` there, the 800000000 above is a different value from the same call, and the equality of the two functions that `GuestCurrentCpu` requires is not measured on a console. One title only logs it (`CPU: %llu Hz`)
