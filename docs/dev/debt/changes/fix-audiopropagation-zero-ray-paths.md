# libSceAudioPropagation

## change lacks acoustic propagation

- [libSceAudioPropagation](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) lacks acoustic propagation: no ray is traced against rooms, portals or materials, and `sceAudioPropagationSystemSetRays` only checks its records. Source attributes 5, 6 and 10 and the system attribute `0x20001` are checked and have no effect; portal rows are only returned by `sceAudioPropagationPortalQueryInfo`, and the openness is stored and not read. Allocated CPU work memory is mostly unused. Path calculation, ray getters and rendering have their own entries below. Destroying a room, portal, source or material after its system was destroyed returns 0 without native lifetime semantics being confirmed. Occlusion and reverb are absent.

## add Unknown function info

- [sceAudioPropagationSourceSetAudioPaths](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) follows the firmware 13.40 probes and module reading of [#31020](https://github.com/boykopovar/AnyPS5/pull/31020): a null list returns `ErrorNullPointer` and a count of 0 `ErrorInvalidArgument`. Every entry descriptor, data pointer, gain and point position is checked before any entry is applied. The entries are then applied in order as `sceAudioPropagationSourceSetAudioPath` applies one path, which is where path and point descriptors are checked, so an entry it refuses returns its error after the earlier ones took effect. A path named twice and a path of another source are accepted. An unknown source handle throws. The 40-byte entry layout is from PPSA21564 01.007.000 (the loop before the call at `0xf52396`): descriptor `0x010107d9` and size `0x28`, a path handle at +16, a pointer to a 224-byte path description at +24 and a float gain at +32.
