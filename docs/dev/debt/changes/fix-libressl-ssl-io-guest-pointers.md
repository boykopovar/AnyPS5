# libSceLibreSsl

## add Functional

- [SSL_pending and SSL_get_error guest pointer checks](../../../core/libs/prx/libSceLibreSsl/src/SslIo.cpp) (libSceLibreSsl) - copy `LibreSslSsl`, `LibreSslMethod`, `LibreSslSslInternal`, `LibreSsl::Bio`, and `Ssl3InternalWarnAlert` through `GuestCopyIn_nid_no_patch` while preserving `errno` in `SSL_pending_nid_postfix` and `SSL_get_error_nid_postfix`, throwing `std::invalid_argument` on unreadable pointers; console behavior on faulted pointers is unverified.
