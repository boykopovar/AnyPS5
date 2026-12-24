# libSceLibreSsl3

## add Functional

- [X509_set_pubkey](../../../core/libs/prx/libSceLibreSsl3/src/X509SetPubkey.cpp) (libSceLibreSsl3) - for a key that `i2d_PUBKEY` can encode (RSA and named-curve EC), the stored `X509_PUBKEY` also gets its `algor` object (OID and NULL/OID parameter) and `publicKey` bit string decoded from the SPKI, in addition to the key pointer. `X509_PUBKEY_get0_param` and `X509_sign` can therefore see the encoded key after `X509_set_pubkey`; `i2d_X509` still throws on a modified certificate until `#32201` lands. RSA-PSS is covered only when `#32225` lands, otherwise `i2d_PUBKEY` throws for it. Unsupported keys free the new object, return 0 and keep the old key as LibreSSL does. Console behaviour is not measured.
