# libSceHttpCache

## change [libSceHttpCache additional exports]

- [libSceHttpCache additional exports](../../../core/libs/prx/libSceHttpCache/Export.cpp) - these name/NID pairs are present in the inspected export inventory and now use their firmware 13.42 parameter lists. `sceHttpCacheEnableCacheInfo` takes one `bool`; the host has no IPMI cache-info service, so it tracks the active table, clears it on replacement or disable, and returns 0. `sceHttpCacheUnregisterCacheInfoUrl` takes the URL and removes it from that table while enabled.

## remove | `sceHttpCacheUnregisterCacheInfoUrl` | `3JQc1T-fvmc` |

## change [`sceHttpCacheClearCacheInfo` and `sceHttpCacheRemoveTag`]

- [`sceHttpCacheRemoveTag`](../../../core/libs/prx/libSceHttpCache/Export.cpp): the last parameter stays untyped; firmware 13.42 reads a string pointer at its offset 8, taken as a request record's URL ([reading](https://github.com/boykopovar/AnyPS5/issues/21850#issuecomment-6939803983)). The host clears a stored tag matching that user and URL; the console answer for an unknown tag or URL was not read. [`sceHttpCacheClearAllUserTags`](../../../core/libs/prx/libSceHttpCache/Export.cpp) keeps its inferred list of at most 20 user ids, and a title-process `dlsym` resolved `sceHttpCacheRemoveTag` and `sceHttpCacheClearAllUserTags` under the bare name, unmeasured.

## add Functional

- [sceHttpCacheEnableCacheInfo, sceHttpCacheClearCacheInfo, sceHttpCacheUnregisterCacheInfoUrl and sceHttpCacheRemoveTag](../../../core/libs/prx/libSceHttpCache/Export.cpp) (libSceHttpCache) - these follow the [13.42 disassembly readings](https://github.com/boykopovar/AnyPS5/issues/21850#issuecomment-6939803983), not a console. `ClearCacheInfo` returns `0x817a0014` while disabled and `0x817a0013` for an unregistered user other than `0xFE`; a valid call clears the cache-info table. `UnregisterCacheInfoUrl` returns `0x817a0012` for a null or unreadable URL and `0x817a0014` while disabled, then removes the URL. `RemoveTag` keeps the unknown-cache and null-tag/argument `0x817a0011` checks, reads the URL pointer at target+8 and clears matching stored tags; unreadable input returns `0x817a0012`. The IPMI cache-info service is not modelled, so a valid Enable or Unregister returns 0.
