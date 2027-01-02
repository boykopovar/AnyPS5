# libSceOpusCeltEnc

## add Functional

- [sceOpusCeltEncTerminate and sceOpusCeltEncCreateEx](../../../core/libs/prx/libSceOpusCeltEnc/Export.cpp) (implemented via [OpusEncoderLibrary](../../../core/libs/prx/libSceOpusCeltEnc/include/OpusEncoder.hpp)) - console behavior for unreadable non-null `context` pointers is unmeasured; throwing `unreadable context` after a failed `GuestCopyIn_nid_no_patch` is a host-safety fallback that preserves `errno`. Closes when: unreadable `context` pointers are measured on the console

# libSceOpusSilkEnc

## add Functional

- [sceOpusSilkEncTerminate and sceOpusSilkEncCreateEx](../../../core/libs/prx/libSceOpusSilkEnc/Export.cpp) (implemented via [OpusEncoderLibrary](../../../core/libs/prx/libSceOpusCeltEnc/include/OpusEncoder.hpp)) - console behavior for unreadable non-null `context` pointers is unmeasured; throwing `unreadable context` after a failed `GuestCopyIn_nid_no_patch` is a host-safety fallback that preserves `errno`. Closes when: unreadable `context` pointers are measured on the console
