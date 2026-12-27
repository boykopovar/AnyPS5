# libSceNgs2.native

## add Unknown function info

- [NGS2 QueryInfo on a non-voice handle](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) (libSceNgs2.native) - on firmware 13.590.001 a payload calling `sceNgs2VoiceQueryInfo` with handle `0x1234` and info `0x4001` took SIGSEGV with that address as the fault address, before returning (one logged run in a payload process). The native library now checks the handle address with `GuestReadable_nid_no_patch`: an unreadable handle calls `GuestFault_nid_no_patch`, while a readable handle of the wrong type keeps returning `0x804A8203`; the PS4 `libSceNgs2` build always returns the error.
