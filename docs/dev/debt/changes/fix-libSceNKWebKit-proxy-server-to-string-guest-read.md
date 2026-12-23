# libSceNKWebKit

## add Functional

- [`WebCore::toString(Vector<ProxyServer>)` guest pointer behaviour](../../../core/libs/prx/libSceNKWebKit/src/ProxyServer.cpp) (libSceNKWebKit) - the console's behaviour for unreadable guest vector, element, host `StringImpl` or character storage is unmeasured; the export copies the vector header, each `ProxyServer` element and the host `StringImpl` header with `GuestReadable_nid_no_patch`/`GuestCopyIn_nid_no_patch` and copies the host characters with `GuestCopyIn_nid_no_patch`, throwing `std::invalid_argument` while preserving `errno`. Closes when: console behavior for invalid guest pointers in `toString` is verified on hardware.
