# libSceLibreSsl3

## add Functional

- [ECDSA_do_sign](../../../core/libs/prx/libSceLibreSsl3/src/EcdsaSig.cpp) (libSceLibreSsl3) - not checked on a console. It signs through libSceLibreSsl's exported `ECDSA_sign` and decodes its DER `r` and `s` into a new `ECDSA_SIG`, the reverse of [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ecdsa/ecdsa.c#L519-L599) `ecdsa.c`, where `ECDSA_sign` encodes the result of `ECDSA_do_sign`. A key without a group or private key returns null, but no error code is queued. A null key, which LibreSSL dereferences, throws, and a negative length or a null digest with a nonzero length throw through libSceLibreSsl's `ECDSA_sign`. `EC_KEY_METHOD` dispatch is not modelled. Closes when: compared with the console.

## remove | `ECDSA_do_sign` |
