# libSceJsc

## add Unknown function info

- [`WTFLogAlwaysV` guest pointer validation](../../../core/libs/prx/libSceJsc/src/WtfAssertions.cpp) (libSceJsc) - console fault behavior for invalid guest `format` or `args` (`VaList`) pointers is unverified; `WTFLogAlwaysV` copies NUL-terminated `format` strings in page-bounded chunks through `GuestArenaPrepareHostRead_nid_no_patch` / `GuestReadable_nid_no_patch` / `GuestCopyIn_nid_no_patch`, validates and copies non-null `VaList` arguments through `GuestCopyIn` / `GuestArena::HostWrite` / `GuestWritable` / `GuestCopyOut`, and throws `std::invalid_argument` while preserving `errno`.
