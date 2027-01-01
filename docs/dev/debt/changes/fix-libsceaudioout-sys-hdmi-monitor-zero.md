# libSceAudioOut

## change [sceAudioOutSysGetHdmiMonitorInfo]

- [sceAudioOutSysGetHdmiMonitorInfo](../../../core/libs/prx/libSceAudioOut/src/AudioOut.cpp) - native validation requires a non-null buffer and exactly 384 bytes, then accepts types 1 and 16. Mapped pointer/size/type errors are 0x80260004/06/0C. The host still zeroes type 1 output and throws for type 16: native monitor descriptors and system audio settings are unavailable. Driver initialization failures and service errors are not represented. The zero fill now goes through `GuestCopyOut_nid_no_patch`, so an unwritable non-null buffer answers 0x80260004 instead of faulting the host; the console's behaviour on unmapped memory is unmeasured.
