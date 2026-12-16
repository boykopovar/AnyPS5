# libSceLibreSsl3

## add Functional

- [OBJ_create and OBJ_cleanup](../../../core/libs/prx/libSceLibreSsl3/src/Objects.cpp) (libSceLibreSsl3) - unverified on console. The module registry follows [LibreSSL 4.0.0](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/objects/obj_dat.c): NIDs increment from 1056 (overflow throws), and cleanup clears the entries without resetting the counter. Duplicate OIDs or names replace only that index, with older NIDs reachable until cleanup. The 4.0.0 OID syntax uses one separator and 64-bit arcs. Invalid text leaves the registry unchanged. Host allocation failures queue ERR_R_MALLOC_FAILURE. Named objects use flags 0 and are borrowed until cleanup. Null or unreadable OID pointers and unreadable supplied names fault. Closes when: compared with the console.

## change [OBJ_find_sigid_algs]

- [OBJ_find_sigid_algs](../../../core/libs/prx/libSceLibreSsl3/src/SignatureAlgorithms.cpp) - console identifiers/mappings and certificate interoperability are unverified. Only the 33 mappings with built-in IDs below 956 from [LibreSSL 4.0.0](https://github.com/libressl/openbsd/tree/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/objects), including zero-digest identifiers, are present; the 18 higher-ID built-in mappings and dynamically created objects return no match without changing outputs, before or after object creation/cleanup. A match does not establish availability of the named algorithms. Closes when: the missing higher-ID signature mappings and firmware mappings are verified.
