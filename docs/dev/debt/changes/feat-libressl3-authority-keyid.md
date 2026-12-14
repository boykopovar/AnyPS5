# libSceLibreSsl3

## change [`X509V3_EXT_d2i`]

- [`X509V3_EXT_d2i`](../../../core/libs/prx/libSceLibreSsl3/src/X509V3ExtD2i.cpp) (libSceLibreSsl3) - console ABI, allocator and error queues unverified. otherName, ediPartyName, constructed keyid, time and `onlySomeReasons` strings and non-string indefinite lengths throw; directoryName keeps shorter nesting. Every standard method of LibreSSL 4.0.0 `ext_dat.h` decodes into 4.0.0's layout, and the prototype and NID dispatch follow `x509_lib.c` and `v3_lib.c`. Malformed values return null with 4.0.0's queue for tested vectors. Null inputs throw where upstream dereferences them; negative lengths return null. Closes when: compared with the console.
