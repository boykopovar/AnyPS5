# libSceLibreSsl3

## add Functional

- [X509_free, X509_INFO_free and X509_STORE_free](../../../core/libs/prx/libSceLibreSsl3/src/X509.cpp) (libSceLibreSsl3) - console ABI and layouts are unverified. They delegate to libSceLibreSsl's shared teardown helpers with a native `EVP_PKEY_free` adapter for cached `LibreSsl3EvpPkey` keys; mixed-module certificates holding parent `EVP_PKEY` objects are unsupported. Cleanup handles shared certificate fields, `X509_INFO` encrypted data, and `X509_STORE` lookups/verify parameters, while certificate `ex_data` or cached extensions, `X509_CRL`/`X509_PKEY` in `X509_INFO`, stored CRLs in `X509_STORE`, and `X509_VERIFY_PARAM` policies still throw. Existing native key teardown limits apply. Certificates passed to `X509_free` must be full `LibreSslX509`/`LibreSsl3Certificate`-sized heap allocations, not the partial 32-byte `LibreSsl3X509`; teardown reads fields directly. Closes when: compared with the console.
