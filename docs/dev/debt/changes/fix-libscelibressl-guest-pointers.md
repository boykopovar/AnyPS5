# libSceLibreSsl

## change [SSL_get_peer_cert_chain]

- [SSL_get_peer_cert_chain](../../../core/libs/prx/libSceLibreSsl/Export.cpp) (libSceLibreSsl) - not measured on a PS5: its signature and null handling follow LibreSSL 2.5.4 ssl_lib.c and ssl.h; the returned chain is borrowed from session->internal->sess_cert, whose peer-chain fields remain unmapped, so it throws for a non-null session before reading it. A null SSL or session returns null; an unreadable SSL faults through `GuestFault_nid_no_patch` instead of crashing the host, unmeasured on PS5.

## add Functional

- [BN_CTX_start and BN_CTX_end guest pointers](../../../core/libs/prx/libSceLibreSsl/src/Bignum.cpp) (libSceLibreSsl) - console behavior for these pointers is not measured, and a readable but forged context (`BignumContext` vector internals) is still trusted, as on `main`; unreadable, unwritable or null contexts fault through `GuestFault_nid_no_patch` with `errno` preserved instead of crashing the host.
- [SSL_SESSION_free and SSL_set_session guest pointers](../../../core/libs/prx/libSceLibreSsl/src/SslSession.cpp) (libSceLibreSsl) - console behavior for these pointers is not measured; unreadable or unwritable connection or session pointers fault through `GuestFault_nid_no_patch` with `errno` preserved instead of crashing the host.
