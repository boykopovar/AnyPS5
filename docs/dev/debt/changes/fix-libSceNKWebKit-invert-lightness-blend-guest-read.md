# libSceNKWebKit

## add Functional

- [`InvertLightnessFilterOperation::blend` guest type reads](../../../core/libs/prx/libSceNKWebKit/src/FilterOperation.cpp) (libSceNKWebKit) - the console's behaviour for a null/unreadable `this` or an unreadable `from` is unmeasured; the export snapshots the 1-byte `FilterOperation::m_type` of `this` (and of `from` when present) at offset 12 with `GuestArenaPrepareHostRead_nid_no_patch`/`GuestReadable_nid_no_patch`/`GuestCopyIn_nid_no_patch`, throws `std::invalid_argument` for null/unreadable input while preserving `errno`, and otherwise returns `RefPtr(this)` when the types differ or a new invert-lightness operation. Closes when: console behavior for invalid guest pointers in `blend` is verified on hardware.
