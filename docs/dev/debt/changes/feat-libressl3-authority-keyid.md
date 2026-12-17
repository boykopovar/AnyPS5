# libSceLibreSsl3

## change [`X509V3_EXT_d2i`]

- [`X509V3_EXT_d2i`](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtD2i.cpp) (libSceLibreSsl3) - console ABI and allocator unverified. Prototype, NID dispatch and decoded structures follow LibreSSL 4.0.0 `x509_lib.c`, `v3_lib.c`, `ext_dat.h` and the ASN.1 templates. Of the dispatch table's standard methods only 371 throws `NotImplemented_nid_no_patch`; otherName, ediPartyName, constructed keyid/time strings, a constructed IDP `onlysomereasons` and non-string indefinite lengths throw too. Malformed values return null with 4.0.0's queue for tested vectors; directoryName keeps shorter nesting and unverified allocation queues. Null inputs throw where upstream dereferences them; negative lengths return null. Closes when: compared with the console.
