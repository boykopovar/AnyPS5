# libSceLibcInternal

## add Unknown function info

- [std::collate<char> and _Strcollx guest pointer validation](../../../core/libs/prx/libSceLibcInternal/Collate.cpp) (libSceLibcInternal) - console fault behavior for invalid guest pointers or non-executable facet vtable entries is unverified; constructors/destructor validate `self`, `locinfo`, and `localeName` via `GuestArena::HostWrite` / `GuestCopyOut` / `GuestCopyIn`, `_Strcollx` reads NUL-terminated strings via page-chunked `GuestCopyIn`, `do_compare`/`do_transform`/`do_hash` copy input ranges via `GuestCopyIn` and publish `do_transform` results via `GuestCopyOut` (releasing heap string storage on failure), and `compare`/`hash` validate facet vtable entries via executable-address checks (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; unsupported hosts throw `NotImplemented_nid_no_patch`), throwing `std::invalid_argument` while preserving `errno`.
