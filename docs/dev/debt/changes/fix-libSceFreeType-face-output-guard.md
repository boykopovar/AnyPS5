# libSceFreeType

## add Functional

- [FT_New_Face, FT_New_Memory_Face, FT_Open_Face](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - a non-null `FT_Face*` output that the host may not write returns `FT_Err_Invalid_Argument` before the face is registered, so the guest output keeps its bytes and no face is published; the console's error for an unwritable output pointer is not measured. The three exports share the publication helper, which probes the output pointer and copies it out through the guest-write guard; a refused copy rolls the registration back. A null output keeps the existing no-op success.
