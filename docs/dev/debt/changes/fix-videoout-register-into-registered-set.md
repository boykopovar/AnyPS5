# libSceVideoOut

## change [sceVideoOutRegisterBuffers2 over registered buffers]

- [sceVideoOutRegisterBuffers2 over registered buffers](../../../core/libs/prx/libSceVideoOut/src/Buffer.cpp) (libSceVideoOut) - a call whose buffer slots are already registered returns `SLOT_OCCUPIED` (0x80290010) and changes nothing, as EVO Player (PPSA99039) [measured](https://github.com/sainsaji/EVO-PLAYER-PS5/blob/2db44b5294657b12bf91666154a05f029ddb5aa2/projects/evoplayer/media/src/evo_agc_runtime.c#L2830-L2838) for set 0 and buffers 0 and 1. One more buffer for a registered set, in a free slot, returns `INVALID_VALUE` (0x80290001), as a PS5 on system software 12.40 did for set 0 and buffer 2 after buffers 0 and 1; it answered `SLOT_OCCUPIED` for buffers 0 to 2 in set 0 or set 1. Not measured, and still thrown: occupied slots in `sceVideoOutRegisterBuffers`, the PS4 call.
