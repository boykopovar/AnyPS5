# libSceLibreSsl3

## add Functional

- [d2i_ECParameters](../../../core/libs/prx/libSceLibreSsl3/src/EcAsn1.cpp) (libSceLibreSsl3) - nothing is checked on the console. Explicit parameters equal to one of the eleven mbedtls curves build that curve's group, which keeps its NID where LibreSSL's has curve name 0 and is encoded as a named curve; others build a group with curve name 0. Seeds and the base point's conversion form are dropped. Groups mbedtls cannot multiply on (even order, over 521 bits) use affine arithmetic; over a composite modulus, an inverse that does not exist throws. Input past 4096 bytes is not read. Errors carry no file, line or data; otherwise they follow [LibreSSL 4.0.0](https://github.com/libressl/openbsd/tree/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto) `ec_asn1.c` and the ASN.1, BN and EC point code it calls. A key whose slot cannot be restored after a failed `*in` write leaks. It works only on libSceLibreSsl keys.
