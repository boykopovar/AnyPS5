# libSceSystemService

## change Without `ANYPS5_LANGUAGE` the language is English (United States)

- [sceSystemServiceParamGetInt](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - console language numbers 0-30 follow [OpenOrbis](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/06fcf7fd108fa080035cdd3259ed22eb07e0508c/include/orbis/_types/sys_service.h#L54-L83), with 30 (Ukrainian) from PPSA99505/PPSA99002 (unconfirmed on console). Parameter 400 returns the same value without SDK-version remapping or the 10.01/12.60 `0x80a10003` check. Without `ANYPS5_LANGUAGE` (or when empty/auto) the language comes from the host locale once per process, falling back to 1 (`EnglishUs`); `ANYPS5_DATE_FORMAT` and `ANYPS5_TIME_FORMAT` still default to 1.

## change `ANYPS5_LANGUAGE=auto` takes the console language from the host locale

- [sceSystemServiceParamGetInt](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - unset, empty, or `ANYPS5_LANGUAGE=auto` maps the host locale via [LanguageLocale.hpp](../../../core/libs/prx/libSceSystemService/LanguageLocale.hpp) as a host convenience (console choices and title reactions unmeasured; malformed `ANYPS5_LANGUAGE` throws).

# libSceUserService

## change [sceUserServiceGetKeyboardType, sceUserServiceGetJapaneseInputType, sceUserServiceGetTraditionalChineseInputType]

- [sceUserServiceGetKeyboardType, sceUserServiceGetJapaneseInputType, sceUserServiceGetTraditionalChineseInputType](../../../core/libs/prx/libSceUserService/Export.cpp) (libSceUserService) - reports keyboard type from `ANYPS5_LANGUAGE` (host locale by default) using the owner's 0-29 table (Ukrainian/30 maps to US English 20) and 0 input variants for the four valid users (`USER_SERVICE_ERROR_UNKNOWN_USER` otherwise); invalid `ANYPS5_LANGUAGE` throws via `sceSystemServiceParamGetInt`.
