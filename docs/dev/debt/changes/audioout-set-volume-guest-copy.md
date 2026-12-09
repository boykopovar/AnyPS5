# libSceAudioOut

## add [sceAudioOutSetVolume guest input]

- [sceAudioOutSetVolume guest input](../../../core/libs/prx/libSceAudioOut/src/AudioOut.cpp) - the console result for an unmapped or partially unreadable non-null `vol` array is unmeasured. AnyPS5 copies each flagged channel entry with `GuestCopyIn_nid_no_patch` while preserving caller `errno` and returns `0x80260004` before updating any channel gain if a read fails.
