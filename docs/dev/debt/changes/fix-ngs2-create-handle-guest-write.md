# libSceNgs2.native

## add Functional

- [sceNgs2SystemCreate, sceNgs2SystemCreateWithAllocator, sceNgs2RackCreate and sceNgs2RackCreateWithAllocator output handles](../../../core/libs/prx/libSceNgs2.native/src/System.cpp) (libSceNgs2.native, libSceNgs2) - output handles are checked with `GuestWritable_nid_no_patch` and written through `WriteGuest` before publishing the system or rack, preserving `errno`, avoiding partial writes across a page boundary, and tearing down initialized job managers, `UserFx2` voices and allocator buffers on failure. Returning `SCE_NGS2_ERROR_INVALID_OUT_ADDRESS` for an unwritable output handle is a host-safety fallback; whether the console faults or returns an error on unmapped memory is unmeasured.
