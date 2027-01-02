# libSceOpusDec

## add Functional

- [sceOpusDecCtl output writes](../../../core/libs/prx/libSceOpusDec/include/OpusDecoder.hpp) (libSceOpusDec, shared with `sceOpusCeltDecCtl`) - console behavior for unwritable getter or request `-1` output pointers is unmeasured; returning `0x8174000d` (`0x8140000d` for CELT) via `GuestWritable_nid_no_patch` and `GuestCopyOut_nid_no_patch` is a host-safety fallback matching the error code returned by `sceOpusMultistreamDecCtl` and `sceOpusDecInitialize` (which call `GuestCopyOut_nid_no_patch` without a `GuestWritable_nid_no_patch` pre-check). Concurrent page-protection changes between the writability check and copy remain unguarded.

# libSceOpusCeltDec

## add Functional

- [sceOpusCeltDecCtl output writes](../../../core/libs/prx/libSceOpusCeltDec/Export.cpp) (libSceOpusCeltDec, implemented via [OpusDecoderLibrary](../../../core/libs/prx/libSceOpusDec/include/OpusDecoder.hpp)) - console behavior for unwritable getter or request `-1` output pointers is unmeasured; returning `0x8140000d` via `GuestWritable_nid_no_patch` and `GuestCopyOut_nid_no_patch` is a host-safety fallback matching the error code returned by `sceOpusCeltDecInitialize` (which calls `GuestCopyOut_nid_no_patch` without a `GuestWritable_nid_no_patch` pre-check). Concurrent page-protection changes between the writability check and copy remain unguarded.
