# libSceNpCommon

## add Unknown function info

- [_sceNpMsgPackStrUtilIsValidUtf8String and _sceNpMsgPackStrUtilIsValidUtf8StringWithSize](../../../core/libs/prx/libSceNpCommon/Strings.cpp) (libSceNpCommon) - validate a host copy of the text, read through GuestCopyIn_nid_no_patch; text that cannot be read is reported as not valid UTF-8, a host-safety fallback because the functions return a bool, with console behavior unmeasured. The repository has no source for these functions to compare with.
