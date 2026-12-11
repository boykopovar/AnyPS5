# libSceIcu

## add Unknown function info

- [ICU UList and keyword-values iterator guest pointer validation](../../../core/libs/prx/libSceIcu/List.cpp) (libSceIcu) - Console fault behavior on unmapped, read-only, or corrupt guest `UList`, `UListNode`, `UEnumeration`, `status`, or `resultLength` spans is unverified; `List.cpp` exports validate guest reads, open `GuestArena::HostWrite` before writes, re-read list endpoints after allocator callbacks, release newly allocated blocks and `forceDelete` payloads on post-allocation refusal without leaving dangling endpoint links, check forward chains for unreadable or repeated nodes in `ulist_deleteList`, check acyclicity, reciprocal links, and tail linkage in `ulist_removeString`, and throw `NotImplemented_nid_no_patch` while preserving `errno`.
