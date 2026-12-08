# libSceIcu

## add Unknown function info

- [`u_unescape` and `u_unescapeAt` guest pointer and callback validation](../../../core/libs/prx/libSceIcu/Unescape.cpp) (libSceIcu) - console fault behavior for invalid guest `offset`, `guestSource`, `guestDestination`, or non-executable `characterAt` callback pointers is unverified; `u_unescapeAt_nid_postfix` validates `offset` via `GuestCopyIn` / `GuestArena::HostWrite` / `GuestWritable` / `GuestCopyOut` (synchronizing live offset updates without raw dereferences) and verifies `characterAt` executability (Windows `VirtualQuery`, macOS `mach_vm_region`, Linux `HostMapping::Find`; unsupported hosts throw `std::runtime_error`), and `u_unescape_nid_postfix` reads `guestSource` in page-bounded chunks and writes `guestDestination` via `GuestArena::HostWrite` / `GuestCopyOut`, throwing `std::invalid_argument` while preserving `errno`.
