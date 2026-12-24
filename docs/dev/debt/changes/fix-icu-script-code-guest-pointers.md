# libSceIcu

## add Unknown function info

- [`uscript_getCode` guest pointer validation](../../../core/libs/prx/libSceIcu/ScriptCode.cpp) (libSceIcu) - console fault behavior for invalid guest `nameOrAbbrOrLocale`, `fillIn`, or `error` pointers is unverified; `uscript_getCode_nid_postfix` copies guest `error` words and NUL-terminated `nameOrAbbrOrLocale` strings (page-bounded) through `GuestArenaPrepareHostRead_nid_no_patch` / `GuestReadable_nid_no_patch` / `GuestCopyIn_nid_no_patch` and writes `fillIn` and `error` through `GuestArena::HostWrite` / `GuestWritable_nid_no_patch` / `GuestCopyOut_nid_no_patch`, throwing `std::invalid_argument` while preserving `errno`.
