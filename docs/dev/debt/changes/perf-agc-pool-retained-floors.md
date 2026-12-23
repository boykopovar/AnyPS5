# libSceAgcDriver

## change [Changed-copy snapshots]

- [Changed-copy snapshots](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - not measured on a title or a hardware GPU, only tested on lavapipe: the device-local copy a staged region compares its shader's stores against at the copy-back is held while a batch that uses it is pending and returns to the buffer pool's device tier after, instead of staying with every cached build. How much device memory that frees in a long session is unknown. With `APS5_STAGING_POOL_MIB=0` each use of an idle build allocates and frees device memory, and so does a device tier over its budget on other systems than Windows. On Windows a tier over its budget keeps buffers released within `APS5_POOL_RELEASE_HYSTERESIS_MS`, up to twice its budget, and goes back within it only when a buffer is next returned to it or memory pressure releases idle buffers.
