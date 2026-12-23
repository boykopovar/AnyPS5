# libSceLibreSsl3

## add Functional

- [X509_set_pubkey](../../../core/libs/prx/libSceLibreSsl3/src/X509SetPubkey.cpp) (libSceLibreSsl3) - for a key that `i2d_PUBKEY` can encode (RSA, RSA-PSS and EC), the stored `X509_PUBKEY` now also gets its `algor` object (OID and NULL/OID parameter) and `publicKey` bit string decoded from the SPKI, in addition to the key pointer that was already stored. `X509_PUBKEY_get0_param`, `X509_sign` and `i2d_X509` can therefore see the encoded key after `X509_set_pubkey`. Keys without available SPKI encoding keep the previous pkey-pointer-only store. Console behaviour is not measured.
