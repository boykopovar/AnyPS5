# libSceLibreSsl3

## add Functional

- [X509_NAME_add_entry_by_txt](../../../core/libs/prx/libSceLibreSsl3/src/X509NameAddEntryByTxt.cpp) (libSceLibreSsl3) - follows LibreSSL 4.0.0 x509name.c, x_name.c, a_strnid.c, a_mbstr.c, a_utf8.c, a_print.c and a_object.c. Covers the measured text-field lookup, app-chosen string type, set numbering and name editing paths. Unsupported: BOOLEAN, NULL and OBJECT payloads throw `NotImplemented_nid_no_patch`; a custom string table and per-field mask override are not read; error data is not added to the queue; console behaviour of the accepted inputs and the rejection results is unmeasured. Closes when: the deferred payloads and custom string tables are implemented and the behaviour is compared with a console module.

## remove `0IxWzLyU8PI`
