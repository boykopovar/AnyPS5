# libSceLibreSsl

## change [EVP_PKEY_new]

- [EVP_PKEY_new](../../../core/libs/prx/libSceLibreSsl/src/PkeyLifecycle.cpp) - PS5 behavior has not been independently measured. The 56-byte LP64 layout and initial values (`references` and `save_parameters` set to 1, all other fields and padding zeroed) follow LibreSSL 2.5.4 [evp.h](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/evp.h) and [p_lib.c](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/p_lib.c). Allocation failure returns null without queuing `ERR_R_MALLOC_FAILURE` (queued by `SSL_CTX_use_PrivateKey_ASN1`), and unwritable allocations are freed and throw `std::invalid_argument`. LibreSSL3 uses its own 32-byte constructor and release with references at offset 4. Objects from the two modules must not be mixed.
