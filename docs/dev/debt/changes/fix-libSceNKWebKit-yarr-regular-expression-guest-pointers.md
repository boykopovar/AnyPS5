# libSceNKWebKit

## add Functional

- [`JSC::Yarr::RegularExpression` lifetime guest pointer validation](../../../core/libs/prx/libSceNKWebKit/src/YarrRegularExpression.cpp) (libSceNKWebKit) - console fault behavior for invalid guest `RegularExpression` and `RegularExpressionPrivate` pointers in the destructor, assignment and `matchedLength` exports is unverified; the exports copy the `RegularExpression` object and the private `refCount`/`lastMatchLength` fields through `GuestArenaPrepareHostRead_nid_no_patch`/`GuestReadable_nid_no_patch`/`GuestCopyIn_nid_no_patch` and publish writes through `GuestArena::HostWrite`/`GuestWritable_nid_no_patch`/`GuestCopyOut_nid_no_patch`, throwing `std::invalid_argument` while preserving `errno`. Closes when: console behavior for invalid guest pointers in these exports is verified on hardware.
