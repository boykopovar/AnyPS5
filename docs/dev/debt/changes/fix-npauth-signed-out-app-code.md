# libSceNpAuth

## change [sceNpAuthGetAuthorizedAppCode]

- [sceNpAuthGetAuthorizedAppCode](../../../core/libs/prx/libSceNpAuth/Export.cpp): returning `ORBIS_NP_AUTH_ERROR_INVALID_ARGUMENT` (0x80550301) for unmapped or unreadable parameter pointers is a defensive host-safety fallback (console unmeasured). The five-argument ABI and 40-byte request parameter are recovered. After pointer, size, user, option and request-ID validation, a synchronous request returns `SCE_NP_ERROR_SIGNED_OUT` without writing the outputs, as `sceNpAuthGetAuthorizationCodeV3` does, because `sceNpGetState` reports the user signed out; the console result for a signed-out user is unmeasured. An asynchronous request returns the same with `APS5_NET_DISCONNECTED` set and otherwise throws. Authorization and asynchronous result delivery remain unimplemented. Client-ID storage is copied as 136 bytes by the firmware; its internal fields and the complete output-code format remain unresolved.
