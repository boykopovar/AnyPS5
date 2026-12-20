# libSceAudio3d

## remove [libSceAudio3d](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - `sceAudio3dObjectSetAttributes`

## change [sceAudio3dPortSetAttribute, sceAudio3dBedWrite and sceAudio3dBedWrite2]

- [sceAudio3dPortSetAttribute, sceAudio3dBedWrite and sceAudio3dBedWrite2](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - the float port attributes and bed PCM use checked guest reads and preserve caller `errno`. Unreadable input returns `0x80EA0004` (`AUDIO3D_ERROR_INVALID_PARAMETER`). This outcome is unverified on firmware 13.42.

## add Functional

- [libSceAudio3d object spatialization](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - `sceAudio3dObjectSetAttributes` stores validated PCM queues, position, gain, spread, priority, passthrough, restricted, head-tracked, output route and `RESET_STATE`. `sceAudio3dPortAdvance` mixes objects with beds via inverse-distance attenuation and stereo panning ([Mixer.hpp](../../../core/libs/prx/libSceAudio3d/Mixer.hpp)). The port stores late reverb level and spread radius. The height-aware setter validates only the pointer's presence under the measured 13.42 contract. Flush drains advanced frames and clears queued object PCM on success. The 3D distance/rear attenuation curve, spread scaling, object flush handling, and AudioOut2 value validation rules remain unmeasured. Closes when: measured on a PS5.

## change [sceAudio3dObjectSetAttributes](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - returning `0x80ea0004`

- [sceAudio3dObjectSetAttributes](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - returning `0x80ea0004` for an unreadable attribute, supported attribute value, PCM descriptor, or sample buffer, or an attribute extent that wraps the host address space, is a host-safety fallback. The host also returns `0x80ea0004` when an object PCM block exceeds one port granule. These results are unverified on firmware 13.42. Guest data copies preserve host `errno` and read descriptors individually.
