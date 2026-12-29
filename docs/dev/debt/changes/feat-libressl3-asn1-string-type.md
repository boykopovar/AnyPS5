# libSceLibreSsl3

## add Functional

- [ASN1_STRING_type](../../../core/libs/prx/libSceLibreSsl3/src/Asn1.cpp) (libSceLibreSsl3) - nothing is checked on the console. The getter takes `const Asn1String*` and reads `type` at offset 4 of the 24-byte object, as [LibreSSL 2.5.4](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/asn1/asn1_lib.c) `asn1_lib.c` does. The module's 4.0.0 `LibreSsl3Asn1String` also puts `type` at offset 4, so no change is needed when the objects come from that layout. The value is returned as stored; it is not normalized. A null or unreadable string throws; the console is not measured. The `_nid_disambig1` name keeps the NID `5XfwSMKO0lA` while `libSceLibreSsl` declares the plain name. Closes when: compared with the console.
