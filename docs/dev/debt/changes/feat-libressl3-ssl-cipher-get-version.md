# libSceLibreSsl3

## add Functional

- [SSL_CIPHER_get_version](../../../core/libs/prx/libSceLibreSsl3/src/Cipher.cpp) (libSceLibreSsl3) - nothing is checked on the console. It reads `id` at offset 16 of the 88-byte `LibreSsl3Cipher` layout and answers from the top byte, as [LibreSSL 2.5.4](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_ciph.c) `ssl_ciph.c` does: 3 is `TLSv1/SSLv3`, 2 is `SSLv2`, anything else is `unknown`. A null cipher returns `(NONE)` where upstream does. An unreadable cipher throws. The `_nid_disambig1` name keeps the NID `ObitwxybGKk` while `libSceLibreSsl` declares the plain name. The parent forwarder returns `unknown` for the `SSLv2` value, so this port changes that answer; LibreSSL 4.0.0 builds the answer from `min_tls` instead of `id`. The layout is what `SSL_get_current_cipher` forwards and is not console-verified. Closes when: compared with the console.
