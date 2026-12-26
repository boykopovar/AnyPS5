# libSceLibreSsl3

## add Functional

- [SSL_CTX_set_ciphersuites](../../../core/libs/prx/libSceLibreSsl3/src/SslCtxCiphersuites.cpp) stores the TLS 1.3 list in `LibreSsl3SslCtx::cipherListTls13` as a `LibreSslStack` of cipher ids `0x03001301`-`0x03001303`, as the port has no `SSL_CIPHER` table; the list is not merged into `cipher_list`. Names match exactly, in the `TLS_*` and the `AEAD-*` spelling; the two CCM suites are recognised and skipped, as LibreSSL 4.0.0 has no cipher for them. An unknown or empty element fails the whole call as `ssl_parse_ciphersuites` does: it returns 0, queues `SSL_R_NO_CIPHER_MATCH` and keeps the previous list, while the empty string is a successful empty list that replaces it. A null context or a null list returns 0 with no error. A successful list frees the stack it replaces. On a libSceLibreSsl context (2.5.4, no TLS 1.3 list) a list that selects no suite returns 1 and one that does throws, both without a write. Console behaviour is unverified. Closes when: compared with the console.

## remove `bpOQdoGE2es`
