# libSceAgcDriver

## add Functional

- [Indirect records stored at another address](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - an indirect dispatch looks for unfinished stores to its arguments only at the address it names. A store recorded through another mapping of the same memory is missed: the dispatch can run with the old counts, or is left out when they are still zero. An indirect draw looks at every address of its records and count, but only where the driver can list them: on Windows, and on Linux inside the write watch. Elsewhere it has the same gap.
