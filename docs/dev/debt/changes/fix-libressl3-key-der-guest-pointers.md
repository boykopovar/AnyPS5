# libSceLibreSsl3

## add Unknown function info

- [Key DER guest pointer validation](../../../core/libs/prx/libSceLibreSsl3/src/KeyDer.cpp) (libSceLibreSsl3) - `d2i_PUBKEY`, `d2i_RSA_PUBKEY`, `d2i_PKCS8_PRIV_KEY_INFO`, `d2i_PKCS8_PRIV_KEY_INFO_bio`, `d2i_PrivateKey_bio`, `i2d_PKCS8_PRIV_KEY_INFO`, `PKCS8_PRIV_KEY_INFO_free`, `EVP_PKCS82PKEY`, `EVP_PKEY2PKCS8` and `DecodeTraditionalPrivateKey` copy guest DER spans, `BIO`/`BIO_METHOD`, `PKCS8_PRIV_KEY_INFO` (and nested `X509_ALGOR`/`ASN1_OBJECT`/`ASN1_STRING`/`ASN1_TYPE`), `EVP_PKEY` and `input`/`output` pointer slots via fault-safe guest copies; invalid, unreadable or unwritable guest pointers throw `std::invalid_argument` while preserving `errno`, freeing newly decoded objects and leaving previous `*output` and `*input` intact because console behaviour on unmapped memory is unmeasured.
