# libSceLibreSsl3

## add Functional

- [RSA_sign and RSA_verify](../../../core/libs/prx/libSceLibreSsl3/src/RsaCrypto.cpp) (libSceLibreSsl3) - nothing is checked on the console. For a key of this module, the `DigestInfo` follows LibreSSL 4.0.0 [`encode_pkcs1`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/rsa/rsa_sign.c#L87-L123): any object of the module's object table, or one `OBJ_create` added to libSceLibreSsl, gives its OID with a null parameter; a type with no object queues `OBJ_R_UNKNOWN_NID` then `RSA_R_UNKNOWN_ALGORITHM_TYPE`, and an object without an OID, `NID_undef` included, queues `RSA_R_THE_ASN1_OBJECT_IDENTIFIER_IS_NOT_KNOWN_FOR_THIS_MD`. Closes when: compared with the console.
