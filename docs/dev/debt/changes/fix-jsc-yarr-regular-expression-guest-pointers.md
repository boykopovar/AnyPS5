# libSceJsc

## add Unknown function info

- [`JSC::Yarr::RegularExpression` and `JSC::Yarr::replace` guest pointer validation](../../../core/libs/prx/libSceJsc/src/YarrRegularExpression.cpp) (libSceJsc) - console fault behavior for invalid guest `RegularExpression`, `RegularExpressionPrivate`, `StringReference`, `StringImpl`, character buffer, or `matchLength` pointers is unverified; constructors, `match`, `searchRev`, `isValid`, `replace`, and `JscRegularExpressionRelease_nid_no_patch` copy guest structs and string data through `GuestArenaPrepareHostRead_nid_no_patch` / `GuestReadable_nid_no_patch` / `GuestCopyIn_nid_no_patch` (pre-checking readability before allocating host buffers), track owned `RegularExpressionPrivate` allocations and their `libregexp` bytecode pointers, and publish guest writes via `GuestArena::HostWrite` / `GuestWritable_nid_no_patch` / `GuestCopyOut_nid_no_patch`, throwing `std::invalid_argument` while preserving `errno`.
