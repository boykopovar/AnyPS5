# libSceFreeType

## add Functional

- [FT_New_Face, FT_New_Memory_Face, FT_Open_Face](../../../core/libs/prx/libSceFreeType/Export.cpp) (libSceFreeType) - a non-null `FT_Face*` output the module cannot write faults the module and publishes no face: FreeType stores a created face with a plain `*aface = face` (`3rdparty/freetype/src/base/ftobjs.c:2846`) and validates nothing before it, so the console faults on that store. The three exports share a publication helper that probes the output pointer before registering the face and copies the handle out through the guest-write guard; a copy refused after the probe rolls the registration back and releases the native face only after the guest stream bridge `FT_Done_Face` closes the stream through, then the module faults. A null output reaches FreeType as a null `FT_Face*`: a negative `face_index` query succeeds without publishing, while a non-negative index returns `FT_Err_Invalid_Argument` (`ftobjs.c:2614`).
