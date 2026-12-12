# libSceAgcDriver

## add Functional

- [Growth rebuilds after a release](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - a release of a retired import wakes a growth rebuild of the cached address space only when an owed run, or a range of it not imported yet, fits the host import budget with the imports it replaces credited as `importRunAt` credits them, or when the next import window of a watched range that `budgetedImportPieces` imports in windows fits beside what is pinned. Room that only the evicting retry of a build copying more than `APS5_ADDRESS_COPY_MAX_MIB` would make wakes none, so such a run stays copied until the next full build.
