# libSceNKWebKit

## add Functional

- [TrackPrivateBase constructor guest pointer behaviour](../../../core/libs/prx/libSceNKWebKit/src/TrackPrivateBase.cpp) (libSceNKWebKit) - console fault behavior for an unwritable or unreadable guest `self` in `WebCore::TrackPrivateBase::TrackPrivateBase` is unmeasured; the constructor checks `self` under `GuestArena::HostWrite` and `GuestWritable_nid_no_patch` before writing the library vtable and `refCount`, throwing `std::invalid_argument` while preserving `errno`. Closes when: console behavior for invalid guest pointers in this constructor is verified on hardware.
