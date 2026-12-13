# libSceLibreSsl3

## add Functional

- [SSL_version](../../../core/libs/prx/libSceLibreSsl3/src/Ssl.cpp) (libSceLibreSsl3) - nothing is checked on the console. `SSL_new` and `SSL_set_bio` still forward to `libSceLibreSsl`, so every SSL object here is the parent's 232-byte `LibreSslSsl`, and the getter takes `const LibreSslSsl*` and reads its `version` at offset 0, as [LibreSSL 2.5.4](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_lib.c) `ssl_lib.c` does. The 4.0.0 `LibreSsl3Ssl` layout also puts `version` at offset 0, so the read needs no change if the constructor moves to that layout. A fresh SSL returns the method's version, because the parent's `SSL_new` copies it from the method. A null SSL throws where the parent faults. The `_nid_disambig1` name keeps the NID `u+8oP5YDJhQ` while `libSceLibreSsl` declares the plain name. Closes when: compared with the console.
