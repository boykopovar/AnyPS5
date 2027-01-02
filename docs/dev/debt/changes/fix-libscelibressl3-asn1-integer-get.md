# libSceLibreSsl3

## add Functional

- [ASN1_INTEGER_get](../../../core/libs/prx/libSceLibreSsl3/src/Asn1IntegerGet.cpp) (libSceLibreSsl3) - not checked on a console. It follows LibreSSL 4.0.0 [`a_int.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/a_int.c#L134-L324), which 3.7.3 matches: a value that does not fit 64 bits gives -1 and queues `ASN1_R_TOO_LARGE` or `ASN1_R_TOO_SMALL`, another type gives -1 and queues `ASN1_R_WRONG_INTEGER_TYPE`, and a negative length gives -1. Null data with a positive length gives 0 as in libSceLibreSsl, where 4.0.0 reads through it, and an unreadable integer or data throws as there. libSceLibreSsl keeps its 2.5.4 conversion. Closes when: compared with the console.
