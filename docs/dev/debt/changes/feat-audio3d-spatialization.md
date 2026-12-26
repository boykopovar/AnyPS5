# libSceAudio3d

## remove [libSceAudio3d](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - `sceAudio3dObjectSetAttributes`

## change [sceAudio3dPortSetAttribute, sceAudio3dBedWrite and sceAudio3dBedWrite2]

- [sceAudio3dPortSetAttribute, sceAudio3dBedWrite and sceAudio3dBedWrite2](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - the float port attributes and bed PCM use checked guest reads and preserve caller `errno`. Unreadable input returns `0x80EA0004` (`AUDIO3D_ERROR_INVALID_PARAMETER`). This outcome is unverified on firmware 13.42.

## add Functional

- [libSceAudio3d object spatialization](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - the console's distance and rear attenuation, spread, object flush, passthrough and ambisonics values and AudioOut2's value checks are unmeasured. An ambisonic channel (9, any value except `0xFFFFFFFF`) is not decoded: the object plays in the centre unless passthrough is 1 or 2. `sceAudio3dPortAdvance` mixes objects and beds with inverse-distance attenuation and stereo panning ([Mixer.hpp](../../../core/libs/prx/libSceAudio3d/Mixer.hpp)); passthrough (6) 1 and 2 play it only on the left or right, others except 0 in the centre. Ids follow shadPS4's `OrbisAudio3dAttributeId`. Priority, restricted (10), output route (11), late reverb have no effect. The height-aware setter checks only that the pointer is present, as firmware 13.42 does. Flush drains advanced frames and clears queued object PCM on success. Closes when: ambisonic objects are decoded and the rest is measured on a PS5.

## change [sceAudio3dObjectSetAttributes](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - returning `0x80ea0004`

- [sceAudio3dObjectSetAttributes](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - returning `0x80ea0004` for an unreadable attribute, supported attribute value, PCM descriptor, or sample buffer, or an attribute extent that wraps the host address space, is a host-safety fallback. The host also returns `0x80ea0004` when an object PCM block exceeds one port granule. These results are unverified on firmware 13.42. Guest data copies preserve host `errno` and read descriptors individually.
