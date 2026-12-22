# libSceLibreSsl3

## add Functional

- [X509_NAME_add_entry_by_txt](../../../core/libs/prx/libSceLibreSsl3/src/X509NameAddEntryByTxt.cpp) (libSceLibreSsl3) - covers the measured text-field lookup, app-chosen string type, set numbering and name editing paths. Unsupported: BOOLEAN, NULL and OBJECT payloads throw `NotImplemented_nid_no_patch`; a custom string table and per-field mask override are not read; error data is not added to the queue; runtime-registered long names are not found by `LookupName`; console behaviour of the accepted inputs and the rejection results is unmeasured. Closes when: the deferred payloads and registry lookup are implemented and the behaviour is compared with a console module.

## remove `0IxWzLyU8PI`
