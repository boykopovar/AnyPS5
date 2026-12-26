# libSceLibreSsl3

## add Unknown function info

- `PEM_read_bio_PrivateKey`, `PEM_read_RSAPrivateKey`, `PEM_read_bio_PUBKEY`, and `PEM_write_bio_PrivateKey` ([`core/libs/prx/libSceLibreSsl3/src/PemKeys.cpp`](../../../core/libs/prx/libSceLibreSsl3/src/PemKeys.cpp)): Console behaviour on unmapped or unwritable guest memory is unverified; the implementation rejects unreadable `BIO`, `BIO_METHOD`, `EVP_PKEY`, and key output pointers, as well as unwritable output pointer slots, with `std::invalid_argument` instead of dereferencing guest memory directly.
