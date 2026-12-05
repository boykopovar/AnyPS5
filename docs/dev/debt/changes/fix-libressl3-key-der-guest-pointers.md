# libSceLibreSsl3

## add Unknown function info

- [Key DER guest pointer validation](../../../core/libs/prx/libSceLibreSsl3/src/KeyDer.cpp) (libSceLibreSsl3) - Console behaviour on unmapped or unwritable guest memory is unmeasured; `d2i_PUBKEY`, `d2i_RSA_PUBKEY`, `d2i_PKCS8_PRIV_KEY_INFO`, `d2i_PKCS8_PRIV_KEY_INFO_bio`, `d2i_PrivateKey_bio`, `i2d_PKCS8_PRIV_KEY_INFO`, `PKCS8_PRIV_KEY_INFO_free`, `EVP_PKCS82PKEY`, `EVP_PKEY2PKCS8` and `DecodeTraditionalPrivateKey` throw `std::invalid_argument` instead of faulting when guest DER objects, `BIO`/`BIO_METHOD`, `PKCS8_PRIV_KEY_INFO` (and nested ASN.1 structs), `EVP_PKEY` or `input`/`output` slots are unreadable or unwritable, preserving `errno` and releasing newly decoded objects on write failure.
