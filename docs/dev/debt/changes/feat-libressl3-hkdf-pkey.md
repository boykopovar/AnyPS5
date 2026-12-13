# libSceLibreSsl3

## change [EVP_PKEY_CTX_new_id]

- [EVP_PKEY_CTX_new_id](../../../core/libs/prx/libSceLibreSsl3/src/PkeyContext.cpp) (libSceLibreSsl3) - not verified on the console. It follows `evp_pkey_ctx_new` in LibreSSL 4.0.0 [pmeth_lib.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/evp/pmeth_lib.c#L86-L166) and shares the context allocation and initialisation with `EVP_PKEY_CTX_new`: RSA, RSA-PSS, EC, HKDF, HMAC and TLS1-PRF create a keyless native context, -1 returns null without an error, and a type outside LibreSSL's method table returns null with `EVP_R_UNSUPPORTED_ALGORITHM`. The engine is ignored, as in LibreSSL. CMAC, DH, DSA, Ed25519 and X25519 contexts get LibreSSL's context data and controls, but most of their operations throw.

## add Functional

- [HKDF EVP_PKEY method](../../../core/libs/prx/libSceLibreSsl3/src/HkdfPkey.cpp) (libSceLibreSsl3) - not verified on the console. It has no `ctrl_str` or `copy` slot, so string controls and context duplication of an HKDF context are unsupported; no export of this library reaches either yet. An unreadable salt, key or info pointer passed to `EVP_PKEY_CTX_ctrl` and a null key length passed to `EVP_PKEY_derive` throw as host-safety fallbacks, where LibreSSL dereferences them. The rest follows LibreSSL 4.0.0 [hkdf_evp.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/kdf/hkdf_evp.c): `EVP_PKEY_derive_init` clears every setting, info is capped at 1024 bytes, the extract-only mode writes a whole digest whatever the key length says, and errors go to the KDF library.
