# libSceLibreSsl3

## add Unknown function info

- `i2d_PUBKEY` ([`core/libs/prx/libSceLibreSsl3/src/I2dPubkey.cpp`](../../../core/libs/prx/libSceLibreSsl3/src/I2dPubkey.cpp)): Console behaviour on unmapped or unwritable guest memory is unverified; the implementation rejects unreadable `EVP_PKEY`, EC key/group, and output pointers, as well as unwritable output pointers or buffers, with `std::invalid_argument` instead of dereferencing guest memory directly.
