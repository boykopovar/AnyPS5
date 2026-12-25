# libSceLibreSsl3

## add Functional

- [SSL_get_wbio](../../../core/libs/prx/libSceLibreSsl3/src/Ssl.cpp) (libSceLibreSsl3) - nothing is checked on the console. `SSL_new` and `SSL_set_bio` still forward to `libSceLibreSsl`, so every SSL object here is the parent's 232-byte `LibreSslSsl`, and the getter takes `const LibreSslSsl*` and reads its `wbio` at offset 24, as [LibreSSL 2.5.4](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_lib.c) `ssl_lib.c` does. The 4.0.0 `LibreSsl3Ssl` layout puts `quicMethod` at 16 and `wbio` at 32, so the signature and the read must move to `LibreSsl3Ssl::wbio` when `SSL_new` and `SSL_set_bio` use that layout. A null SSL throws where the parent faults. The `_nid_disambig1` name keeps the NID `ptYKwIWRtmg` while `libSceLibreSsl` declares the plain name. Closes when: compared with the console.
