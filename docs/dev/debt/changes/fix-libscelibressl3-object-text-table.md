# libSceLibreSsl3

## add Functional

- [i2t_ASN1_OBJECT and i2a_ASN1_OBJECT](../../../core/libs/prx/libSceLibreSsl3/src/ObjObj2Txt.cpp) (libSceLibreSsl3) - not checked on a console. As in LibreSSL 4.0.0 [`a_object.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/a_object.c#L428-L532), `i2t_ASN1_OBJECT` is `OBJ_obj2txt` with `no_name` clear, so names come from the module table up to NID 1055, and it keeps that entry's limits: an encoding not in the table prints the object's own long or short name before the dotted form, arcs above 64 bits print where 4.0.0 fails, and an object `OBJ_create` numbered from 956 to 1055 prints the built-in name of that NID. Unreadable pointers throw with the `OBJ_obj2txt` message. `i2a_ASN1_OBJECT` writes `NULL` for a null object or data, `<INVALID>` when no text results and the text otherwise, through libSceLibreSsl's BIO. Closes when: compared with the console.
