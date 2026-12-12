# libSceLibreSsl3

## change [EVP_PKEY_assign, EVP_PKEY_set1_EC_KEY and EVP_PKEY_get1_RSA]

- [EVP_PKEY_assign, EVP_PKEY_set1_EC_KEY and EVP_PKEY_get1_RSA](../../../core/libs/prx/libSceLibreSsl3/src/PkeyAccessors.cpp) - the console bodies are unverified. Replacing a key first releases it as `EVP_PKEY_free` does. assign stores the base type (alias 19 to 6; 66, 67, 70 and 113 to 116) and the key pointer in the 24-byte `EVP_PKEY`; a null key stores the base type and returns 0, as `EVP_PKEY_set_type` runs first; a type in no table queues `EVP_R_UNSUPPORTED_ALGORITHM` and returns 0. `EVP_PKEY_set1_EC_KEY` takes a reference; a null key stores 408 and returns 0. `EVP_PKEY_get1_RSA` returns the RSA key with a reference, queues `EVP_R_EXPECTING_AN_RSA_KEY` for another type, returns null without an error for an RSA-typed key with no RSA, and throws for a null key. Closes when: compared with the console.
