# libSceIcu

## add Unknown function info

- [`ulocimp_getRegionForSupplementalData` guest pointer validation](../../../core/libs/prx/libSceIcu/SupplementalRegion.cpp) (libSceIcu) - console fault behavior for invalid guest `localeID`, `region`, or `status` pointers is unverified; `ulocimp_getRegionForSupplementalData_nid_postfix` copies guest `status` words and non-null NUL-terminated `localeID` strings (page-bounded) through `GuestArenaPrepareHostRead_nid_no_patch` / `GuestReadable_nid_no_patch` / `GuestCopyIn_nid_no_patch`, verifies `status` writability before publishing when status changes, and writes zero-padded `region` and `status` via `GuestArena::HostWrite` / `GuestWritable_nid_no_patch` / `GuestCopyOut_nid_no_patch`, throwing `std::invalid_argument` while preserving `errno`.
