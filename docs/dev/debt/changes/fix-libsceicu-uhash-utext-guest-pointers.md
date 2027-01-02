# libSceIcu

## add Functional

- [uhash setters, uhash_nextElement and UText status](../../../core/libs/prx/libSceIcu/HashTable.cpp) (libSceIcu) - `uhash_setKeyHasher`, `uhash_setKeyComparator`, `uhash_setValueComparator`, `uhash_setKeyDeleter`, `uhash_setValueDeleter` and `uhash_nextElement` copy the guest `UHashtable` and, for `uhash_nextElement`, the position with `GuestCopyIn_nid_no_patch` and write them back with `GuestCopyOut_nid_no_patch`. `uhash_setResizePolicy` checks that the table is readable and writable, then updates it in place so a comparator or free function can change the table during `Rehash`. The `uhash_open` and `uhash_init` functions, `utext_setup`, `utext_openUTF8`, `utext_openUChars`, `utext_clone`, `utext_extract`, `utext_replace`, `utext_copy` and `utext_openConstUnicodeString` copy the guest `UErrorCode` the same way. An unreadable or unwritable pointer calls `GuestFault_nid_no_patch` with the export name; console behavior on those pointers is unverified.
