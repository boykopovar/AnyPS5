# libSceAgcDriver

## add Functional

- [64-bit buffer atomics without room below their copy](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - a 64-bit atomic in a buffer whose base lies 4 bytes past an 8-byte boundary still ends in a BDA fault for unaligned access in two cases: the 4 bytes below the buffer belong to an immutable guest snapshot outside registered memory, or those 4 bytes together with the buffer, or with another buffer that overlaps its copy, exceed the device's `maxStorageBufferRange`. In every other case the copy starts 4 bytes lower and keeps the guest's 8-byte alignment. No title is known to reach either case. Closes when: a copy can start at any guest alignment without sharing bytes with a snapshot, and a view can be bound without its alignment bytes counting against the range limit.
