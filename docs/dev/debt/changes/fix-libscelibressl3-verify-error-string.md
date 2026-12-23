# libSceLibreSsl3

## add Functional

- [X509_verify_cert_error_string](../../../core/libs/prx/libSceLibreSsl3/src/VerifyErrorString.cpp) (libSceLibreSsl3) - not checked on a console. It follows LibreSSL 4.0.0 [`x509_txt.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_txt.c#L61-L195), which 3.7.3 matches: the low 32 bits of the code select the text, codes 1 and 62 to 69 have their own texts, and any other code gives the fixed `Unknown certificate verification error` rather than a numbered text in a shared buffer. libSceLibreSsl keeps its 2.5.4 table, which a firmware 11.60 PS5 confirmed for that module. Closes when: compared with the console.
