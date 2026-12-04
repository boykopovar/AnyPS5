# libSceAgcDriver

## add Functional

- [Frame capture after a failure](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - a crash that bypasses libc failure reports or interrupts a thread holding the recorder leaves the capture unfinished. A failure reported on another thread waits up to 2 s for the recorder. CPU stores after the last memory delta are not recorded.
