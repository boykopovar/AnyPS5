# libSceHttpCache

## change [libSceHttpCache additional exports]

- [libSceHttpCache additional exports](../../../core/libs/prx/libSceHttpCache/Export.cpp) - these name/NID pairs are present in the inspected export inventory. Firmware 13.42 gives `sceHttpCacheEnableCacheInfo` one `bool` ([reading](https://github.com/boykopovar/AnyPS5/issues/21850#issuecomment-6939803983), disassembly only); the host keeps only its enabled flag and the calls are listed under Silent stubs. On a PS5 (firmware 11.60, payload process; a title process may differ) `dlsym` on the handle of `libSceHttpCache.sprx` resolved `sceHttpCacheEnableCacheInfo` under the bare name (one run); nothing was called, so its parameters and result stay unverified.

## remove | `sceHttpCacheUnregisterCacheInfoUrl` | `3JQc1T-fvmc` |

## change [`sceHttpCacheClearCacheInfo` and `sceHttpCacheRemoveTag`]

- [`sceHttpCacheRemoveTag`](../../../core/libs/prx/libSceHttpCache/Export.cpp): the type of its last parameter is unknown, so it is declared as an untyped pointer; firmware 13.42 reads a string pointer at its offset 8, so it may be a request record ([reading](https://github.com/boykopovar/AnyPS5/issues/21850#issuecomment-6939803983)). The pointer types of [`sceHttpCacheClearAllUserTags`](../../../core/libs/prx/libSceHttpCache/Export.cpp) (a list of at most 20 entries, taken as user ids) and [`sceHttpCacheRegisterCacheInfoUrl`](../../../core/libs/prx/libSceHttpCache/Export.cpp) are inferred from the checks. On a PS5 (firmware 11.60, payload process; a title process may differ) `dlsym` on the handle of `libSceHttpCache.sprx` resolved `sceHttpCacheRemoveTag` and `sceHttpCacheClearAllUserTags` under the bare name (one run); nothing was called, so their signatures stay unverified.

## add Functional

- [sceHttpCacheRemoveTag](../../../core/libs/prx/libSceHttpCache/Export.cpp) (libSceHttpCache) - checks follow the [13.42 disassembly reading](https://github.com/boykopovar/AnyPS5/issues/21850#issuecomment-6939803983), not a console: an unknown cache or a null tag/last argument returns `0x817a0011`; it copies the tag, reads the URL pointer at target+8 and clears matching stored tags. The console's answer past the checks is the IPMI service's reply, which was not read; returning 0 and `0x817a0012` for a null or unreadable URL pointer are host choices.

## add Silent stubs

- [sceHttpCacheEnableCacheInfo, sceHttpCacheClearCacheInfo and sceHttpCacheUnregisterCacheInfoUrl](../../../core/libs/prx/libSceHttpCache/Export.cpp) (libSceHttpCache) - the host keeps only an enabled flag: Enable always returns 0, Clear returns `0x817a0014` while disabled and `0x817a0013` for an unregistered user other than `0xFE`, and Unregister returns `0x817a0012` for a null URL and `0x817a0014` while disabled. The host has no IPMI cache-info service, so enabled calls succeed without tracking URLs.
