# libSceAgcDriver

## add Functional

- [Imports of GPU mappings on the map import thread](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Lifecycle.cpp) (libSceAgcDriver) - only on Windows does a GPU mapping queue its host import to a map import thread and return; Linux and macOS import on the mapping thread, or leave an import that needs the GPU lock to first use. The thread still holds the GPU lock to make an import that replaces another, including one of the whole run that replaces an import a use made before the thread reached the mapping. A join over live or pending storage images, whose save before the unwatch needs the GPU lock, with no budget room without evicting, over direct imports that must be retired first, or over pages that recorded work writes, is still made at its use under the GPU lock. Work recorded after a join was handed over is not waited for, so a GPU store into its pages while the thread makes the import can be lost.
