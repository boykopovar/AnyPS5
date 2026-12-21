# libSceAgcDriver

## add Functional

- [Imports of GPU mappings on the map import thread](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Lifecycle.cpp) (libSceAgcDriver) - only on Windows does a GPU mapping queue its host import to one map import thread and return; Linux and macOS still import on the mapping thread, or on a host thread it waits for, and leave an import that needs the GPU lock to first use when another thread holds it. An import that replaces or joins an existing one is still made while the map import thread holds the GPU lock, so a draw or a dispatch waits for it. A use before the thread reaches the mapping still imports on use, on the queue worker, and the thread may then replace that import with one of the whole run, again under the GPU lock.
