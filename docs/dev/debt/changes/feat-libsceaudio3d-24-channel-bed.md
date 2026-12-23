# libSceAudio3d

## change [sceAudio3dBedWrite2]

- [sceAudio3dBedWrite2](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - AudioOut2's handling of a 24-channel bed on the console is not measured, and the PS4-process branch still refuses 24 because that branch's answer is not measured. Firmware 13.42 accepts 24 channels besides 2, 6 and 8 in `sceAudio3dBedWrite2` and passes the bed to AudioOut2; `sceAudio3dBedWrite` shares its check here. The host mixes a bed to stereo for a type-126 AudioOut port, reading channels 0, 1, 2, 4, 5, 6 and 7 as it does for an 8-channel bed, and never reads channels 9 to 24
