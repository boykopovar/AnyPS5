# libSceLibreSsl3

## add Functional

- [SSL_get_verify_result](../../../core/libs/prx/libSceLibreSsl3/src/Ssl.cpp) (libSceLibreSsl3) - nothing is checked on the console. `SSL_new` still forwards to `libSceLibreSsl`, so SSL objects here use the parent's 232-byte `LibreSslSsl`, and the getter reads its 64-bit `verifyResult` at offset 160, as [LibreSSL 2.5.4](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_lib.c) `ssl_lib.c` does. A null SSL throws where the parent faults. The `_nid_disambig1` name keeps the NID `A9aDQi3tJMI` while `libSceLibreSsl` declares the plain name. Closes when: compared with the console.
