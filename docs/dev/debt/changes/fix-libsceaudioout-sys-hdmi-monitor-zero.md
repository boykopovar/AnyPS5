# libSceAudioOut

## add Unknown function info

- [sceAudioOutSysGetHdmiMonitorInfo](../../../core/libs/prx/libSceAudioOut/src/AudioOut.cpp) (libSceAudioOut) - answers `0x80260004` for a null `info`, `0x80260006` unless `size` is `0x180`, and `0x8026000C` for a type other than HDMI (1) or 16, which throws; the zeroed `0x180`-byte buffer is written with one `GuestCopyOut_nid_no_patch`, so an unwritable non-null `info` answers `0x80260004` instead of faulting the host. That fallback and the contents the console returns are unmeasured.
