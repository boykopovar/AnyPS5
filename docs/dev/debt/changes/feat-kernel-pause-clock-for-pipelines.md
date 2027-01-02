# libSceAgcDriver

## add Opt-in draw paths

- [Guest clock pause for pipeline builds](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (`APS5_PAUSE_CLOCK_FOR_PIPELINES`) - Host pipeline work has no console equivalent. Check audio and frame pacing per title. With this option on, foreground shader preparation, compute or graphics pipeline builds, linking and waits for the same pipeline or its libraries can pause every guest thread's monotonic clock (`clock_gettime` monotonic IDs, `sceKernelGetProcessTime`, `sceKernelGetProcessTimeCounter`, `sceKernelReadTsc`). Kernel, POSIX and libc++ relative sleeps follow paused time. A non-cancellable sleep can wait indefinitely if a build never returns. Wall clocks and timed waits use real time. Resident hits, background builds, journal replay and frame capture alone do not request pipeline holds.
