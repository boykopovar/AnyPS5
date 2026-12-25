# libSceAgcDriver

## add Functional

- [Joins of host imports prepared on the map import thread](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Lifecycle.cpp) (libSceAgcDriver) - `vkAllocateMemory` of a host-pointer import can read and write back byte 0 of each 4 KiB page, so a title store there in between is lost. An import made at a first use still has this window (a join, prepared on the map import thread on Windows, or an import the mapping call left out), as does a map-time import whose widened run covers already mapped ranges. A prepared join dropped before its publish costs one more import. A join over live or pending storage images, whose save before the unwatch needs the GPU lock, or with no budget room without evicting, is still made at its use under the GPU lock.
