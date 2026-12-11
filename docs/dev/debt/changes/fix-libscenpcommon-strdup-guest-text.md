# libSceNpCommon

## add Unknown function info

- [_sceNpHeapStrdup, _sceNpHeapStrndup, _sceNpAllocatorStrdup and _sceNpAllocatorStrndup](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - read the text through GuestTextLength and GuestCopyIn_nid_no_patch and allocate only once its length is known; returning null for text that cannot be read is a host-safety fallback with console behavior unmeasured. The repository has no source for these functions to compare with.
