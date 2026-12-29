# libSceLibreSsl3

## add Functional

- [X509_set_pubkey](../../../core/libs/prx/libSceLibreSsl3/src/X509SetPubkey.cpp) - allocates a zeroed 24-byte `X509_PUBKEY` with the supplied `EVP_PKEY`, takes a reference on that key as LibreSSL's `X509_PUBKEY_set` does, and stores it at certificate-info offset 48; a null certificate, certificate info or key returns 0. The previous `X509_PUBKEY` is freed after the new one is stored, releasing its reference on the old key, as `X509_PUBKEY_set` frees `*x`. The PS5 layout and console behaviour are unverified. Closes when: compared with the console.

## remove `409ieWBMPUk`
