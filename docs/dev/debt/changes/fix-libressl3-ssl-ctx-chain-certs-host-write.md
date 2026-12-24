# libSceLibreSsl3

## add Functional

- [SSL_CTX chain cert HostWrite guards](../../../core/libs/prx/libSceLibreSsl3/src/SslCtxChainCerts.cpp) (libSceLibreSsl3) - open `GuestArena::HostWrite` before `GuestWritable_nid_no_patch` and `std::atomic_ref` updates in `SSL_CTX_add0_chain_cert_nid_postfix`, `SSL_CTX_clear_chain_certs_nid_postfix`, and `ReleaseCertificate`, using an RAII `RestoreErrno` guard; console behavior on faulted pointers is unverified.
