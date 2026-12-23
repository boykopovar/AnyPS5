# libSceNKWebKit

## add Functional

- [`WebCore::proxyServersForURL` guest pointer behaviour](../../../core/libs/prx/libSceNKWebKit/src/ProxyServerCurl.cpp) (libSceNKWebKit) - the console's behaviour for an unwritable guest `ProxyServerVector` result is unmeasured; the export checks the result object under `GuestArena::HostWrite` and `GuestWritable_nid_no_patch` before clearing `buffer`, `capacity` and `size`, throwing `std::invalid_argument` while preserving `errno`. Closes when: console behavior for invalid guest pointers in `proxyServersForURL` is verified on hardware.
