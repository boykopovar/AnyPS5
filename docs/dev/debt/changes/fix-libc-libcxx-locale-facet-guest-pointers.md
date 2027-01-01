# libc

## add Unknown function info

- [std::__1::locale::facet and std::__1::locale::id guest pointer validation](../../../core/libs/prx/libc/src/LibcxxLocaleFacet.cpp) (libc) - `std::__1::locale::facet::~facet`, `std::__1::locale::facet::__on_zero_shared`, and `std::__1::locale::id::__get` validate guest facet, vtable, deleting-destructor target, and locale-id memory before dereferencing or writing, throwing `std::invalid_argument` on unreadable, unwritable, or non-executable targets; console behavior for invalid pointers is unverified.
