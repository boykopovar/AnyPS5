# libSceAgcDriver

## add Functional

- [Writes through another direct-memory address](../../../core/libs/prx/libSceAgcDriver/Execution/src/AliasWrites.cpp) (libSceAgcDriver) - only the saves of depth planes, stencil planes, storage images and unit shadows look for them. A read through one address does not see an image result still pending under another address, and a CPU write through another address counts only once the driver has stamped it.
