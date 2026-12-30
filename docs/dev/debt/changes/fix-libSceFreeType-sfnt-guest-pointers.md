# libSceFreeType

## add Unknown function info

- [FT_Sfnt_Table_Info and FT_Load_Sfnt_Table guest pointer validation](../../../core/libs/prx/libSceFreeType/src/Sfnt.cpp) (libSceFreeType) - console fault behavior for invalid guest pointers is unverified; both exports validate guest `GuestFaceRec` and `GuestFace` pointers via `GuestCopyIn` before reading `host`, returning `FT_Err_Invalid_Face_Handle` on unreadable or mismatched handles, and `FT_Sfnt_Table_Info` validates and writes `tag` and `length` through `GuestArena::HostWrite`, `GuestWritable`, and `GuestCopyOut` while preserving `errno`.
