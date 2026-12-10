# libSceLibreSsl

## add Unknown function info

- [EVP_DigestVerifyInit and EVP_DigestVerifyFinal guest pointer validation](../../../core/libs/prx/libSceLibreSsl/src/DigestVerify.cpp) (libSceLibreSsl) - Console fault behavior on unmapped or unwritable guest memory is unverified; `EVP_DigestVerifyInit`, `EVP_DigestVerifyFinal`, and internal `EVP_PKEY_CTX` helpers throw `std::invalid_argument` instead of faulting when guest `EVP_MD_CTX`, `pctx`, `EVP_MD`, `EVP_PKEY`, `EVP_PKEY_CTX`, or `signature` spans are unreadable or unwritable. `EVP_DigestVerifyFinal` snapshots `signature` once before verifying.
