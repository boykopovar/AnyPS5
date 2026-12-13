# libSceIcu

## add Unknown function info

- [`locale_getKeywordsStart` guest pointer validation](../../../core/libs/prx/libSceIcu/Locale.cpp) (libSceIcu) - console fault behavior for invalid or unterminated guest `localeID` pointers is unverified; `locale_getKeywordsStart_nid_postfix` scans `localeID` in page-bounded chunks through `GuestArenaPrepareHostRead_nid_no_patch` / `GuestReadable_nid_no_patch` / `GuestCopyIn_nid_no_patch`, stopping at the first `'@'` or `'\0'` and throwing `std::invalid_argument` while preserving `errno` on unreadable memory.
