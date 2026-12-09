# libSceSystemService

## change [sceShellCoreUtil and sceLncUtil status queries]

- [sceShellCoreUtil and sceLncUtil status queries](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - a null output throws `NotImplemented_nid_no_patch` in `sceShellCoreUtilIsEyeToEyeDistanceAdjusted`, whose answer comes from a service that is not measured, as does a user ID other than `USER_SERVICE_INITIAL_USER_ID` in both eye-to-eye queries (as in `sceMoveOpen`). `sceShellCoreUtilGetSocialScreenStatus` returns 0x80e30003 for a null output, where the library writes through it and faults. The other null outputs follow [BunnyFl's measurements](https://github.com/boykopovar/AnyPS5/pull/9586#issuecomment-6362292920) of firmware 13.42's library: 0x80e30003 from the three `sceShellCoreUtil` `Get*Status` getters and, by forwarding, `sceSystemServiceGetRemoteplayStatus`, and 0x80940005 from `sceLncUtilIsPs2Emu`
