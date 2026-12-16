# libSceAcm

## change [`sceAcmBatchJobNotification`]

- [`sceAcmBatchJobNotification`](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - what its nonzero second argument means and what the DSP later writes into the 128-byte notification object are unverified. The checks and the 16-byte job it appends follow `libSceAcm.sprx` on firmware 13.42 (`0x84d0`, read from disassembly, not run on a console). An inaccessible batch, batch buffer or notification pointer calls `GuestFault_nid_no_patch`, as the firmware accesses them directly and faults there; a null pointer or zero value keeps `SCE_ACM_ERROR_BAD_POINTER` and an unaligned notification keeps `SCE_ACM_ERROR_ALIGNMENT`.
