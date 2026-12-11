# libSceAudio3d

## add Functional

- [sceAudio3dPortOpen frame size](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - a failed open stores the granularity and buffer mode of its parameter block before its checks, as firmware 13.42 does, but the frame size the mixer allocates, `sceAudio3dBedWrite2` clamps a bed to, and `sceAudio3dPortPush` and `sceAudio3dAudioOutOpen` size the host output with stays the one the successful open validated, so a rejected open cannot resize the live mixer or its AudioOut handle. Firmware 13.42 reads the stored block for those sizes, so on the console a rejected open while a port is open can change the mixer frame and the bed length accepted; that follow-on sequence is unmeasured. Capturing the length at open follows the `buffer_bytes` capture of `Audio3dAudioOut` in the same file
