# libSceLibreSsl3

## add Functional

- [TLS1-PRF EVP_PKEY method](../../../core/libs/prx/libSceLibreSsl3/src/Tls1PrfPkey.cpp) (libSceLibreSsl3) - not verified on the console. It has no `ctrl_str` slot, because `EVP_PKEY_CTX_ctrl_str` is not exported. An unreadable secret or seed passed to `EVP_PKEY_CTX_ctrl`, and a null key length or key passed to `EVP_PKEY_derive`, fault where LibreSSL dereferences them. The rest follows LibreSSL 4.0.0 [tls1_prf.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/kdf/tls1_prf.c): the seed grows to at most 1024 bytes, a new secret clears the seed, MD5-SHA1 splits the secret between MD5 and SHA-1 as TLS 1.0 does, and errors go to the KDF library.
