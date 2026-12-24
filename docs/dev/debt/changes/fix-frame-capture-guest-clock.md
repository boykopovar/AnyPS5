# libSceAgcDriver

## add Functional

- [Time during a frame capture](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - the title's own `rdtsc`, the wall clocks, timed waits and the GPU clock run on while the recorder stores memory; only the kernel's guest clocks and `sceKernelReadTsc` are held, with the holds of `APS5_PAUSE_CLOCK_FOR_PIPELINES`, which a set `APS5_FRAME_CAPTURE` turns on. A title that steps its frames by `rdtsc` still sees the seconds the snapshot takes as one long frame, and AudioOut's 200 ms timeout for a host queue that does not drain counts held time, so it ends later by the length of the store.
