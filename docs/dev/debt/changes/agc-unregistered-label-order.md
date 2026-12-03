# libSceAgcDriver

## add Functional

- [Label stores of one run in different imports](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - the stores of one label run are recorded with a host visible barrier between them, yet a host read can still see a later store to a different host import before an earlier one (AMD's Windows driver on RDNA1 to RDNA3 does). The cause is not established. The console executes a queue's stores in order. No title is known to depend on it.
