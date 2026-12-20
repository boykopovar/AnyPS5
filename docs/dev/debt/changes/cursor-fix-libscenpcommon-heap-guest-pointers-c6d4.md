# libSceNpCommon

## change [_sceNpHeapMalloc, _sceNpHeapRealloc, _sceNpHeapFree, _sceNpHeapStrdup, _sceNpHeapStrndup, _sceNpAllocatorMalloc, _sceNpAllocatorRealloc, _sceNpAllocatorFree, _sceNpAllocatorStrdup, _sceNpAllocatorStrndup, _sceNpMalloc, _sceNpRealloc and _sceNpFree]

- [_sceNpHeapMalloc, _sceNpHeapRealloc, _sceNpHeapFree, _sceNpHeapStrdup, _sceNpHeapStrndup, _sceNpAllocatorMalloc, _sceNpAllocatorRealloc, _sceNpAllocatorFree, _sceNpAllocatorStrdup, _sceNpAllocatorStrndup, _sceNpMalloc, _sceNpRealloc and _sceNpFree](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - firmware 4.03 disassembly, not measured on a console. Unset mspace: malloc/realloc/dup return null, free ignores a null pointer or mspace. Allocator calls use offsets 0, 8, 0x10 and context 0x18. Heap objects are copied with `GuestCopyIn_nid_no_patch`; a bad heap faults, failed init writes a cleared object, and a bad `NpAllocator` throws.
