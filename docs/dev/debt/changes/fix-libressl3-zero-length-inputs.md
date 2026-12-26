# libSceLibreSsl3

## add Functional

- [BN_bin2bn](../../../core/libs/prx/libSceLibreSsl3/src/BignumDup.cpp) and [BIO_write](../../../core/libs/prx/libSceLibreSsl3/src/BioFields.cpp) (libSceLibreSsl3) - nothing is checked on the console. They follow LibreSSL 4.0.0 [`bn_convert.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/bn/bn_convert.c) (a zero length clears the sign) and [`bio_lib.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/bio/bio_lib.c) (no BIO or a length of 0 or less returns 0), then use libSceLibreSsl. `BIO_puts` of an empty string on a read-only memory BIO still returns -1, 4.0.0 returns 0. Closes when: compared with the console.
