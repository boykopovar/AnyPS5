# libSceAgcDriver

## add Functional

- [Time during a frame capture](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - the recorder holds the kernel's guest clocks while it stores memory. The time stamp counter, the wall clocks, sleeps, timed waits and the GPU clock run on, so a title that steps its frames by `rdtsc` or `sceKernelReadTsc` still sees the seconds the snapshot takes as one long frame.
