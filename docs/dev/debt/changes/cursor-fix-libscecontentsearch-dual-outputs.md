# libSceContentSearch

## change [sceContentSearchSearchContent and sceContentSearchGetNumOfApplication]

- [sceContentSearchSearchContent and sceContentSearchGetNumOfApplication](../../../core/libs/prx/libSceContentSearch/Export.cpp) - console behavior for unwritable non-null count or update-id outputs is unmeasured. AnyPS5 returns `ErrorInvalidArgument` as a host-safety fallback. `SearchContent` still leaves the `infos` buffer untouched because the host library has no content rows.
