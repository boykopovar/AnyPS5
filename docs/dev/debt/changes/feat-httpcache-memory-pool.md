# libSceHttpCache

## change `RemoveTag`, `ClearCacheInfo` and both `WithMemoryPool` forms

- [libSceHttpCache](../../../core/libs/prx/libSceHttpCache/Export.cpp) - `SetQuota` and a non-null `RegisterCacheInfoUrl` throw after validation. `RevalidateWithMemoryPool` follows the complete 13.42 wrapper reading in [issue #21850](https://github.com/boykopovar/AnyPS5/issues/21850#issuecomment-6962993274). `RetrieveWithMemoryPool` size queries and pool filling follow static disassembly of the supplied PRX (SHA-256 `fa6d9e547b08604e4fb7c0245f68800ea6fafaadf7bc5a1328d198744600a7fb`), not a console; it writes next-request headers and URL, then adds a usable stale response. Both pool forms keep the plain forms' core behavior; a null request in `RetrieveWithMemoryPool` still throws through `NotImplemented_nid_no_patch`. Tagged entries are cleared by user; `CreateRequestWithTag` rejects null, empty or over-31-byte tags. Tag rules are not measured. `Init` ignores pool size and stores do not reproduce file errors.

## add Functional

- [sceHttpCacheRetrieveWithMemoryPool and sceHttpCacheRevalidateWithMemoryPool](../../../core/libs/prx/libSceHttpCache/Export.cpp) (libSceHttpCache) - pool size queries and copies follow the documented 13.42 revalidation reading and static disassembly of a supplied PRX whose firmware version is unidentified. A size query (null pool) reads the request and writes only `requiredSize`, so a null `nextRequest` or `response` is accepted there; with a pool, `nextRequest` is written first and a usable stale response is appended. A null request still throws. Invalid guest pointers return `0x817a0012` as a host-safety fallback. The supplied image was not measured on a console.
