# libSceLibreSsl3

## add Functional

- [EVP_PKEY_id](../../../core/libs/prx/libSceLibreSsl3/src/PkeyBaseId.cpp) (libSceLibreSsl3) - nothing is checked on the console. It returns the 32-bit type at the start of the key, as [LibreSSL 4.0.0 p_lib.c](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/evp/p_lib.c#L791-L794) does. A null key throws, where LibreSSL dereferences it, and a key pointer that cannot be read throws `NotImplemented_nid_no_patch` without a change. This export reads only the 32-bit type at the start of the key, so the 32-byte `LibreSsl3EvpPkey` layout is not measured on the console. Closes when: compared with the console.
