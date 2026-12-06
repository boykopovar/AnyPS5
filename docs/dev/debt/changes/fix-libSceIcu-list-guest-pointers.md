# libSceIcu

## add Unknown function info

- [ICU UList and keyword-values iterator guest pointer validation](../../../core/libs/prx/libSceIcu/List.cpp) (libSceIcu) - Console fault behavior on unmapped, read-only, or corrupt guest `UList`, `UListNode`, `UEnumeration`, `status`, or `resultLength` spans is unverified; `List.cpp` exports validate guest reads, open `GuestArena::HostWrite` before writes, re-read list endpoints after allocator callbacks, release newly allocated blocks and `forceDelete` payloads on post-allocation refusal, reject cyclic or broken-link chains before mutating or freeing, and throw `NotImplemented_nid_no_patch` while preserving `errno`.
