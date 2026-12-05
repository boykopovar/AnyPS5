# libSceIcu

## add Unknown function info

- [`uloc_isRightToLeft` and `uloc_getCharacterOrientation` guest pointer validation](../../../core/libs/prx/libSceIcu/RightToLeft.cpp) (libSceIcu) - console fault behavior for invalid guest `locale`/`localeId` or `status` pointers is unverified; both exports copy guest `status` words and NUL-terminated locale strings (page-bounded) through `GuestArenaPrepareHostRead_nid_no_patch` / `GuestReadable_nid_no_patch` / `GuestCopyIn_nid_no_patch`, throwing `std::invalid_argument` while preserving `errno`.
