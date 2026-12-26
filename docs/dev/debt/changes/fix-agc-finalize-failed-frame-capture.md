# libSceAgcDriver

## add Functional

- [Frame capture after a failure](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - a crash that bypasses libc failure reports or interrupts a thread holding the recorder leaves the capture unfinished. A failure reported on another thread waits up to 2 s for the recorder, and the failure report waits up to 5 s in all for the capture to be finished, then goes on and leaves it unfinished. A capture whose startup fails is abandoned without a header. CPU stores after the last memory delta are not recorded.
