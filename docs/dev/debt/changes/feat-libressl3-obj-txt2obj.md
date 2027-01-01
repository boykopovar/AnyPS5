# libSceLibreSsl3

## add Functional

- [OBJ_txt2obj](../../../core/libs/prx/libSceLibreSsl3/src/ObjectFromText.cpp) (libSceLibreSsl3) - not measured on a console. The two passes follow [LibreSSL 4.0.0 `obj_dat.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/objects/obj_dat.c) and [`a_object.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/a_object.c): with `no_name` clear, `OBJ_sn2nid` or `LongNameNid` (added then built-in) returns that object; otherwise the text goes to `EncodeRegisteredObjectText`, a port of `a2c_ASN1_OBJECT_internal`, which queues 4.0.0's reasons. Arcs of 2^64 and above are rejected as too long (155); 4.0.0 wraps 2^64 to 2^64+3. Allocation failure queues `ERR_R_MALLOC_FAILURE` under OBJ (8), where 4.0.0 queues it under ASN1. Named results point into the table or registry (`flags` 0), so freeing is a no-op rather than undefined behaviour.
