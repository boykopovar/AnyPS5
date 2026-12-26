# libSceAgcDriver

## add Functional

- [Writes through another direct-memory address](../../../core/libs/prx/libSceAgcDriver/Execution/src/AliasWrites.cpp) (libSceAgcDriver) - only the saves of depth planes, stencil planes, storage images and unit shadows look for them. They look for buffer and CPU writes, not for another image's save, so when two images share memory through different addresses the one saved last wins, whichever was drawn last. A read through one address does not see an image result still pending under another address, and a CPU write through another address counts only once the driver has stamped it.
