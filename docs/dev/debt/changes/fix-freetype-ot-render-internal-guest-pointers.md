# libSceFreeTypeOt

## add Functional

- [FT_Render_Glyph_Internal guest pointer checks](../../../core/libs/prx/libSceFreeTypeOt/Export.cpp) (libSceFreeTypeOt) - copy `GuestGlyphSlotRec` and `GuestLibrary::host` via `GuestCopyIn_nid_no_patch` while preserving `errno` before validating slot ownership, rejecting faulted pointers via `NotImplemented_nid_no_patch(__func__)`; console behavior on faulted pointers is unverified.
