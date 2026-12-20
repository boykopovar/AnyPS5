# libSceLibreSsl3

## add Functional

- [X509_NAME_oneline](../../../core/libs/prx/libSceLibreSsl3/src/X509NameOneline.cpp) (libSceLibreSsl3) - not checked on a console. It runs libSceLibreSsl's `X509_NAME_oneline` with the module's object lookups, because [LibreSSL 4.0.0 `x509_obj.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_obj.c) differs from 2.5.4 only in the table behind it: an entry takes the short name of its NID up to 1055, so the extended validation attributes print as `jurisdictionCountryName` and the like, and anything else prints through the module `OBJ_obj2txt` with its limits, cut to 80 bytes. `X509_print` takes its issuer and subject from it. An object the forwarded `OBJ_create` numbered from 956 to 1055 prints under the built-in name of that NID. Closes when: compared with the console.
