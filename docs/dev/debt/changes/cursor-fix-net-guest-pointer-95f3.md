# libSceSsl

## add Functional

- [sceSslCreateConnection and sceSslCreateSslConnection](../../../core/libs/prx/libSceSsl/Export.cpp) (libSceSsl) - copy the host name with `CopyGuestString_nid_no_patch` and return `SSL_ERROR_INVALID_VALUE` (`0x8095F007`) when a non-null host is unreadable or has no terminator in 65536 bytes, preserving `errno`. This is a host-safety fallback; the console result for an unmapped or unterminated host, and any host-name length limit, are unmeasured. A null host still returns `SSL_ERROR_INVALID_VALUE` before the context check, and an unknown context still returns `SSL_ERROR_INVALID_ID` without reading the host.
