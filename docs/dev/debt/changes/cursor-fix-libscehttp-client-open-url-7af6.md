# libSceHttp

## add Functional

- [Aps5HttpClient_Open](../../../core/libs/prx/libSceHttp/src/Client.cpp) copies the URL with page-bounded `GuestCopyIn_nid_no_patch` reads and throws `std::invalid_argument` for an unreadable URL, matching a null URL; a failed copy leaves a previously opened client unchanged. This is a host-safety fallback for the `Aps5HttpClient_*_nid_postfix` helper, not a Sony HTTP export.
