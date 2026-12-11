# libSceIcu

## add Functional

- [ureldatefmt_open, ureldatefmt_close, ureldatefmt_format, and ureldatefmt_formatNumeric](../../../core/libs/prx/libSceIcu/RelativeDateTimeFormatter.cpp) forward to vendored ICU4C (`reldatefmt.cpp`) via `RelativeDateTimeFormatterBackend`; in the default build without guest-registered `icudt78l` locale data via `udata_setCommonData`, valid opens return `U_MISSING_RESOURCE_ERROR`, and non-null adopted `UNumberFormat*` handles, foreign formatter handles, and unreadable or unwritable guest pointers throw `NotImplemented_nid_no_patch(__func__)`. Unverified on a console. Closes when: adopted `UNumberFormat*` forwarding and bundled locale data are wired and verified on console.
