# libSceFios2

## remove match PS4 10.71 results without an archive backend

## remove are void no-ops on PS4 10.71

## change are no-ops on PS4 10.71 for valid files and handles

- [sceFiosCachePrefetchFH, sceFiosCachePrefetchFHRange, sceFiosCachePrefetchFHRangeSync, sceFiosCachePrefetchFHSync, sceFiosCachePrefetchFile, sceFiosCachePrefetchFileRange, sceFiosCachePrefetchFileRangeSync and sceFiosCachePrefetchFileSync](../../../core/libs/prx/libSceFios2/src/Control.cpp) (libSceFios2) read nothing ahead: the host calls no filter per operation and every read goes to the kernel, so no cache exists to fill. They return what PS4 10.71 returned for valid files and handles: the async forms a null operation (no callback; `sceFiosOpWait` gets `SCE_FIOS_ERROR_BAD_OP`), the synchronous handle and range forms success, and `sceFiosCachePrefetchFileSync` `SCE_FIOS_ERROR_UNIMPLEMENTED`. Not switched to a throw: a prefetch only fills a cache, so no read returns other data. Closes when: FIOS reads go through a cache that prefetch fills, or the answers with a cache filter installed are measured.

## add Functional

- [`sceFiosCacheFlushSync`, `sceFiosCacheFlushFileSync` and `sceFiosCacheFlushFileRangeSync`](../../../core/libs/prx/libSceFios2/src/Control.cpp) (libSceFios2) - correct as empty bodies: every FIOS read and write goes to the kernel and no cache holds file data, so there is nothing to drop or write back. They return nothing, as on PS4 10.71, where they were no-ops.

## change Cache and prefetch: [probed exports]

- Cache and prefetch: [probed exports](../../../core/libs/prx/libSceFios2/src/Control.cpp) (libSceFios2) - `sceFiosCacheContainsFileRangeSync` returns `SCE_FIOS_ERROR_BAD_INDEX` for every path and range, the PS4 10.71 answer without a cache filter, for an existing and for a missing file. It agrees with the prefetch exports: no range is ever cached on the host, and none is filled. Not switched to 0 or false: `BAD_INDEX` is the measured answer, and the answer with a cache filter installed, for a range read or not, is not measured. Closes when: measured with a cache filter.

## change Archive: [probed exports]

- Archive: [probed exports](../../../core/libs/prx/libSceFios2/src/Control.cpp) (libSceFios2) - `sceFiosArchiveGetMountBufferSize`, `sceFiosArchiveMount`, `sceFiosArchiveMountWithOrder`, `sceFiosArchiveUnmount` and their Sync forms throw if an import resolves to the host library. The host mounts no archive. PS4 10.71 returned a null operation or `SCE_FIOS_ERROR_UNIMPLEMENTED` without an archive backend. On Windows and Linux, the relinker prioritizes bundled modules for imports they provide ([Architecture](../ARCHITECTURE.md#overview)). Closes when: FIOS paths resolve inside mounted PSARC archives, with the console's mount answers measured.
