# libSceAgcDriver

## add Functional

- [Time during a frame capture](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - the time stamp counter, the wall clocks, sleeps, timed waits and the GPU clock run on while the recorder stores memory; only the kernel's guest clocks are held. A title that steps its frames by `rdtsc` or `sceKernelReadTsc` still sees the seconds the snapshot takes as one long frame.
