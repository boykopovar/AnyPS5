# libSceAgcDriver

## add Opt-in draw paths

- [Guest clock pause for pipeline builds](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (`APS5_PAUSE_CLOCK_FOR_PIPELINES`) - opt-in. While a queue prepares a compute shader at first use, builds a compute or graphics pipeline, or waits for another thread to build the same pipeline, the guest's monotonic clocks (`clock_gettime` monotonic ids, `sceKernelGetProcessTime`, `sceKernelGetProcessTimeCounter`, `sceKernelReadTsc`) stand still for every guest thread, and a kernel, POSIX or libc++ relative sleep that the pause overlaps ends at its deadline in paused time. Wall clocks and timed waits keep real time. If a build never returns, an uncancellable relative sleep can wait until process exit. Draw shader preparation, background builds, library prebuilds and journal replay do not request a hold. Consoles do not build these pipelines. Check effects on audio and frame pacing per title.
