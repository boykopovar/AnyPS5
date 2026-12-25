# libSceAcm

## remove [Guest output fallback]

## add Functional

- [sceAcm_ConvReverb_SharedInput and sceAcm_Panner](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - an unreadable input, history, filter, output, gains or parameter structure, an unreadable source, parameter, matrix or channel pointer array, an unreadable batch structure, and an unwritable input structure, batch header or panner command block call `GuestFault_nid_no_patch` with `errno` unchanged, since the firmware faults on those pointers; null required pointers and invalid values keep returning `0x81940006`. `sceAcm_ConvReverb_SharedInput` advances the input ring before it reads the history, so a later fault leaves the ring advanced. The firmware's behaviour on these pointers is not measured on a console.
