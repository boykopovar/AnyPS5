# libSceIcu

## add Functional

- [ureldatefmt_open, ureldatefmt_close, ureldatefmt_format, and ureldatefmt_formatNumeric](../../../core/libs/prx/libSceIcu/RelativeDateTimeFormatter.cpp) forward to vendored ICU4C (`reldatefmt.cpp`) via `RelativeDateTimeFormatterBackend`; in the default build without guest-registered `icudt78l` locale data via `udata_setCommonData`, valid opens return `U_MISSING_RESOURCE_ERROR`. A non-null formatter not returned by `ureldatefmt_open` or already closed throws `std::invalid_argument`, where the console's behaviour is undefined and not measured. A null or unreadable `UErrorCode`, a null formatter and an unwritable status or result that ICU writes call `GuestFault_nid_no_patch`. `ureldatefmt_open` throws `NotImplemented_nid_no_patch(__func__)` for a non-null adopted `UNumberFormat*` and an unreadable locale. Unverified on a console. Closes when: adopted `UNumberFormat*` forwarding and bundled locale data are wired and verified on console.
