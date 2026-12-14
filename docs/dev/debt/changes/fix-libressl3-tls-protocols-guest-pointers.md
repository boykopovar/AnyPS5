# libSceLibreSsl3

## add Functional

- [tls_config_parse_protocols](../../../core/libs/prx/libSceLibreSsl3/src/TlsProtocols.cpp) copies non-null guest `text` strings via `CopyGuestString_nid_no_patch` (up to 1 MiB) and writes `protocols` via `GuestCopyOut_nid_no_patch` while preserving `errno` and freeing any temporary duplicate buffer. An unreadable string, or a null or unwritable output where LibreSSL 4.0.0's final store writes, calls `GuestFault_nid_no_patch`; an oversized or unterminated string calls `NotImplemented_nid_no_patch`. Neither is dereferenced on the host.
