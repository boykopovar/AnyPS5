# libSceAgcDriver

## add Functional

- [Label stores of one run in different imports](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - the stores of one label run are recorded back to back between one leading and one trailing barrier; a barrier separates two of them only when they write the same bytes. Stores to different host imports are therefore not ordered against each other, and a host read can see a later one before an earlier one (AMD's Windows driver on RDNA1 to RDNA3 does). The console executes a queue's stores in order. No title is known to depend on it.
