# libSceLibreSsl3

## add Functional

- [X509_set_pubkey](../../../core/libs/prx/libSceLibreSsl3/src/X509SetPubkey.cpp) (libSceLibreSsl3) - for a key that `i2d_PUBKEY` can encode (RSA and named-curve EC), the stored `X509_PUBKEY` also gets its `algor` object (OID and NULL/OID parameter) and `publicKey` bit string decoded from the SPKI, in addition to the key pointer. `X509_PUBKEY_get0_param`, `X509_sign` and `i2d_X509` can therefore see the encoded key after `X509_set_pubkey`; RSA-PSS is covered only without PSS restrictions (`rsa->pss` is null). Keys `i2d_PUBKEY` fails on free the new object, return 0 and keep the old key as LibreSSL does; keys it throws for (restricted RSA-PSS, DSA, EC groups without a LibreSSL curve name) throw here too. Console behaviour is not measured.
