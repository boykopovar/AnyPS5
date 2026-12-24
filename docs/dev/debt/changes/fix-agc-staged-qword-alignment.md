# libSceAgcDriver

## add Functional

- [64-bit buffer atomics directly above a guest snapshot](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - a region whose base lies 4 bytes past an 8-byte boundary starts 4 bytes lower when the dispatch or draw has a buffer with atomics, so its copy keeps the guest's 8-byte alignment. If those 4 bytes belong to an immutable guest snapshot outside registered memory, the region keeps its base, and a 64-bit atomic in its copy still ends in a BDA fault for unaligned access. No title is known to reach this. Closes when: a copy can start at any guest alignment without sharing bytes with a snapshot.
