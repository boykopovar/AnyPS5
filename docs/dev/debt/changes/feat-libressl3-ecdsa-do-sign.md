# libSceLibreSsl3

## add Functional

- [ECDSA_do_sign](../../../core/libs/prx/libSceLibreSsl3/src/EcdsaSig.cpp) (libSceLibreSsl3) - not checked on a console. It signs with the libSceLibreSsl routine behind `ECDSA_sign` and stores the `r` and `s` it returns in a new `ECDSA_SIG`, the reverse of [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ecdsa/ecdsa.c#L519-L599) `ecdsa.c`, where `ECDSA_sign` encodes the result of `ECDSA_do_sign`. A key without a group returns null with no error queued; a key without a private key returns null and queues libSceLibreSsl's ECDSA `ERR_R_PASSED_NULL_PARAMETER`. A null key, which LibreSSL dereferences, throws, and so do a negative length and a null or unreadable digest with a nonzero length. `EC_KEY_METHOD` dispatch is not modelled. Closes when: compared with the console.

## remove | `ECDSA_do_sign` |
