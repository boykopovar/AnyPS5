# libSceAgcDriver

## add Functional

- [Imports of GPU mappings on the map import thread](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Lifecycle.cpp) (libSceAgcDriver) - only on Windows does a GPU mapping queue its host import to a map import thread and return; Linux and macOS import on the mapping thread, or leave an import that needs the GPU lock to first use. The thread still holds the GPU lock to make an import that replaces another, including one of the whole run that replaces an import a use made before the thread reached the mapping. A surface over separately mapped ranges is copied at first use while the thread makes the joined import without the GPU lock and takes the lock only to swap it in; a join it declines (no budget room without evicting, an unwatch that needs the GPU lock) is made at the next use under the GPU lock.
