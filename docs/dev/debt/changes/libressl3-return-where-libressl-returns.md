# libSceLibreSsl3

## change EVP_PKEY_assign, EVP_PKEY_set1_EC_KEY and EVP_PKEY_get1_RSA

- [EVP_PKEY_assign, EVP_PKEY_set1_EC_KEY and EVP_PKEY_get1_RSA](../../../core/libs/prx/libSceLibreSsl3/src/PkeyAccessors.cpp) - the console bodies are unverified. assign stores the type and native key pointer in the 24-byte `EVP_PKEY`; replacing a non-null native key or method throws through `NotImplemented_nid_no_patch` because the type-specific destructor is not modelled. `EVP_PKEY_set1_EC_KEY` assigns the EC key and takes a reference; a null key returns 0. `EVP_PKEY_get1_RSA` returns the RSA key with a reference, queues `EVP_R_EXPECTING_AN_RSA_KEY` and returns null for another key type, returns null without an error for an RSA-typed key that holds no RSA, as LibreSSL does, and throws for a null key. Closes when: compared with the console.
