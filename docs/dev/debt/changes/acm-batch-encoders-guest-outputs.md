# libSceAcm

## add Functional

- [`sceAcm_FFT` and `sceAcm_IFFT`](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - an unreadable batch structure or input or output pointer array entry, and an unwritable job word or final batch offset, call `GuestFault_nid_no_patch` with `errno` unchanged, as do an unwritable reverb job word, descriptor, batch header or final batch for `sceAcm_ConvReverb_SharedInput`, since the firmware does not check pointer accessibility and faults there; null pointers and invalid values keep returning `0x81940006` (`SCE_ACM_ERROR_BAD_POINTER`). The firmware's behaviour on these pointers is not measured on a console.
