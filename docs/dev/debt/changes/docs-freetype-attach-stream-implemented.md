# libSceFreeType

## change [FT_Attach_File]

- [FT_Attach_File](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - console signature and errors are unverified; the adapter follows bundled [FreeType 2.13.3](https://github.com/freetype/freetype/blob/42608f77f20749dd6ddc9e0536788eaad70ea4b5/src/base/ftobjs.c). The guest path is resolved and read into memory like `FT_New_Face`, then attached through a memory stream, so the native call never sees the guest path; attaching metrics a driver does not support (TrueType) returns the native unimplemented error.
