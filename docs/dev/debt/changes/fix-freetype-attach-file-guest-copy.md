# libSceFreeType

## add Functional

- [FT_Attach_File unwritable face](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console behaviour for an unwritable `face` record is unmeasured. After `FT_Attach_Stream` succeeds, if any of `face_flags`, `bbox`, `ascender` or `descender` cannot be written, the call throws through `GuestFault_nid_no_patch` without writing those fields, preserving `errno` across the guest-memory checks and copies; the native face has already attached the stream, and concurrent protection changes across the separate field copies remain uncoordinated.
