# libSceLibcInternal

## add Unknown function info

- [std::locale::facet::_Incref and _Decref guest pointer validation](../../../core/libs/prx/libSceLibcInternal/FacetReferences.cpp) (libSceLibcInternal) - `_Incref` and `_Decref` validate the guest facet's `references` address, alignment, readability, and writability before performing atomic updates, throwing `std::invalid_argument` on invalid, misaligned, unreadable, or read-only guest memory while preserving `errno`; console behavior for invalid pointers is unverified.
