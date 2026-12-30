# libSceHttpCache

## add Functional

- [sceHttpCacheRevalidate and sceHttpCacheSetResponseHeader](../../../core/libs/prx/libSceHttpCache/Export.cpp) (libSceHttpCache) - console behaviour on entry drop and non-`Miss` header replacement is unmeasured: whether firmware 13.60 clears the retained entry and follow-up request on uncacheable `Revalidate` (including `RevalidateWithStale` and non-storable status) or `SetResponseHeader` (including a pending `Miss` entry, stopping `CompleteRequest` from committing it, and making repeat `Retrieve` re-query `Store`), and whether storable `SetResponseHeader` transitions `Hit`, `Revalidate`, `RevalidateWithStale`, `Validated`, and `Dropped` requests to `Miss` (so `SetData` writes the replacement body) while keeping `Replacing` as `Replacing`, was not verified against a PS5.
