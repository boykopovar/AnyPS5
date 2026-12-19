# libSceAgcDriver

## add Functional

- [memory type report](../../../core/libs/prx/libSceAgcDriver/Execution/src/MemoryTypes.cpp) (libSceAgcDriver) - `APS5_TRACE_MEMTYPE` counts a CPU write only where the driver collects the range from the write watch (where GPU work uses it), and not for ranges the watch only assumes were stored (a private mapping, a range watched again). A GPU write counts only when the driver stores changed bytes, marks a range written or keeps it pending in a storage image. Writes are kept per 4 KiB page, so a partial-page write counts as the whole page, and "CPU after GPU" orders writes per guest page, not per alias. The type is read when the line is printed: a range retyped by `sceKernelMtypeprotect` counts under its new type, and a range unmapped since, or whose direct memory was released, counts outside direct memory with the rest of its run. Windows only.
