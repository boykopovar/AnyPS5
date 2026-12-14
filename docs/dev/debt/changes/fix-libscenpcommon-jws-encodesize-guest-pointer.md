# libSceNpCommon

## add Unknown function info

- [sceNpJwsHs256GetEncodeSize](../../../core/libs/prx/libSceNpCommon/Strings.cpp) (libSceNpCommon) - writes the encode size through GuestCopyOut_nid_no_patch; returning NP_UTIL_ERROR_INVALID_ARGUMENT when the pointer cannot be written is a host-safety fallback with console behavior unmeasured.
