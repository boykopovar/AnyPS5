# libSceRtc
## change [sceRtcCheckValid]
- [sceRtcCheckValid](../../../core/libs/prx/libSceRtc/Export.cpp) (libSceRtc) - a time it cannot read calls `GuestFault_nid_no_patch`; on a PS5 (firmware 11.60, payload process; a title process may differ) a null pointer returned `0x80B50002`, as here, and a pointer to unmapped memory (`0x1`) raised SIGSEGV. The pointer cases after that fault were not run.
