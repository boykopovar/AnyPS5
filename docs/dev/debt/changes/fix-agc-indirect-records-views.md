# libSceAgcDriver

## add Functional

- [Indirect records stored at another address](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - an indirect dispatch looks for unfinished stores to its arguments only at the address it names. A store recorded through another mapping of the same memory is missed: the dispatch can run with the old counts, or is left out when they are still zero. An indirect draw, and the check that skips one whose records are empty, look at every address of the records and count only where the driver can list them: on Windows up to 32 addresses, and on Linux while the memory stays in the write watch (an import takes it out where a card write resolves the write protection, unless `APS5_WRITE_WATCH_IMPORTS=watch`). Elsewhere both have the same gap.
