# libSceNgs2.native

## add Functional

- [sceNgs2VoiceControl UserFx2 parameter guest pointers](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) (libSceNgs2.native, libSceNgs2) - console behaviour for an unreadable `Ngs2CustomVoiceUserFx2Param::data` pointer is unmeasured. When a `UserFx2` module has no `control_handler`, both the immediate (`SetUserFxParam`) and deferred (`CaptureParamControl`) paths copy `data` through `ReadGuestBytes` into a temporary or pending buffer before updating voice state, preserving caller `errno` and returning `SCE_NGS2_ERROR_INVALID_OUT_ADDRESS` (`0x804A8010`) on failure without partially overwriting the prior parameter. Modules with a `control_handler` still pass `data` directly to the guest callback.
