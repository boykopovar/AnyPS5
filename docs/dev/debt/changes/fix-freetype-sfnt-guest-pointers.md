# libSceFreeType

## add Functional

- [FT_Sfnt_Table_Info and FT_Load_Sfnt_Table guest output validation](../../../core/libs/prx/libSceFreeType/src/Sfnt.cpp) (libSceFreeType) - Console behaviour on unmapped or read-only guest output pointers is unverified; `FT_Sfnt_Table_Info` and `FT_Load_Sfnt_Table` open `GuestArena::HostWrite` before checking `GuestWritable_nid_no_patch` and transfer `tag`, `length`, and `buffer` through `GuestCopyOut_nid_no_patch` while preserving `errno`, returning `FT_Err_Invalid_Argument` without partial writes instead of faulting.
