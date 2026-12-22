# libSceAgcDriver

## add Functional

- [Read-only buffer tails](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderAddressResources.cpp) (libSceAgcDriver) - a load of an 8 or 16-bit element in the last 1 to 3 bytes of a V# returns 0 when the V# base is aligned to a DWORD, its size is not a multiple of 4 and no shader stage writes it: `wholeDwordRange` binds whole DWORDs only. Views of less than 4 bytes are bound as they are and read right only with `robustStorageBufferAccessSizeAlignment` 1 (NVIDIA); elsewhere `OpArrayLength` counts no DWORD in them. A base off a DWORD boundary has its range rounded up and is not affected. Closes when: read-only ranges are rounded up to a DWORD and loads past the V# size still return 0.
