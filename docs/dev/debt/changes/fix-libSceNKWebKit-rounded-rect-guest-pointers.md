# libSceNKWebKit

## add Unknown function info

- [WebCore::RoundedRect constructors guest pointer validation](../../../core/libs/prx/libSceNKWebKit/src/RoundedRect.cpp) (libSceNKWebKit) - console fault behavior for invalid guest pointers is unverified; `RoundedRect` `C1` and `C2` constructors validate and copy guest `LayoutRect` and `Radii` inputs through `GuestCopyIn` and write `self` through `GuestArena::HostWrite` / `GuestCopyOut`, throwing `std::invalid_argument` on null, unreadable, or unwritable guest memory while preserving `errno`.
