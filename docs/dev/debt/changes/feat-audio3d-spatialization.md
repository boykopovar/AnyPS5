# libSceAudio3d

## remove [libSceAudio3d](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - `sceAudio3dObjectSetAttributes`

## change [sceAudio3dPortSetAttribute, sceAudio3dBedWrite and sceAudio3dBedWrite2]

- [sceAudio3dPortSetAttribute, sceAudio3dBedWrite and sceAudio3dBedWrite2](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - the float port attributes and bed PCM use checked guest reads and preserve caller `errno`. Unreadable input returns `0x80EA0004` (`AUDIO3D_ERROR_INVALID_PARAMETER`). This outcome is unverified on firmware 13.42.

## add Functional

- [libSceAudio3d object spatialization](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - the console's stereo levels, spread, object flush and AudioOut2's value checks are unmeasured. On firmware 13.42 AudioOut2 hands out the object ids; `sceAudio3dPortAdvance` therefore places one like an AudioOut2 object port ([AudioOut2Spatial.cpp](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Spatial.cpp)): passthrough (6), else ambisonics (9), else position, without regard to distance. Spread (0 to 1) times the downmix spread radius moves a positioned object towards the centre; the unit is assumed. The ids follow shadPS4's `OrbisAudio3dAttributeId`. Priority, restricted (10), output route (11), late reverb and height awareness have no effect; the height-aware setter checks only that the pointer is present, as firmware 13.42 does. Flush drains advanced frames and clears queued object PCM on success. Closes when: measured on a PS5.

## change [sceAudio3dObjectSetAttributes](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - returning `0x80ea0004`

- [sceAudio3dObjectSetAttributes](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - returning `0x80ea0004` for an unreadable attribute, supported attribute value, PCM descriptor, or sample buffer, or an attribute extent that wraps the host address space, is a host-safety fallback. The host also returns `0x80ea0004` when an object PCM block exceeds one port granule. These results are unverified on firmware 13.42. Guest data copies preserve host `errno` and read descriptors individually.
