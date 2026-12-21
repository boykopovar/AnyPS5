# libSceLibreSsl

## change [EVP_PKEY_get1_EC_KEY]

- [EVP_PKEY_get1_EC_KEY](../../../core/libs/prx/libSceLibreSsl/src/PkeyLifecycle.cpp#L137) not measured on a PS5: null keys throw on source dereference; EC key storage/refcount is unmapped and throws. Other types return null and queue error (6,0xfff,142), following [LibreSSL 2.5.4 `p_lib.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/p_lib.c#L336-L345), [`evp.h` struct](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/evp.h#L124-L129), [NID](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/objects/obj_mac.num#L408), [reason](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/evp.h#L1453), and [`err.h`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/err/err.h#L163-L244).

## change [SSL_get1_session]

- [SSL_get1_session](../../../core/libs/prx/libSceLibreSsl/Export.cpp#L517) not measured on a PS5: its signature follows [LibreSSL 2.5.4 `ssl.h`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl.h#L1433), and reference acquisition follows [`ssl_sess.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_sess.c#L159-L175), the version reported for firmware 13.40. A null connection throws where LibreSSL dereferences it; an empty session returns null. Connections with a session throw because the session reference-count layout and locking are not implemented.

## change [SSL_CTX_use_PrivateKey_file]

- [SSL_CTX_use_PrivateKey_file](../../../core/libs/prx/libSceLibreSsl/Export.cpp#L399) is not measured on a PS5. LibreSSL 2.5.4 [`ssl_rsa.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libssl/ssl_rsa.c#L579-L615) defines allocation, file-open and invalid-type errors; ASN.1/PEM decoding and key installation throw. Filename control follows [`bss_file.c`](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/bio/bss_file.c#L168-L190) and [L235-L265](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/bio/bss_file.c#L235-L265); error-data formatting is not retained by this queue.
