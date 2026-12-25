# libSceSrcUtl

## change [sceSrcUtilityGetAjmContext]

- [sceSrcUtilityGetAjmContext](../../../core/libs/prx/libSceSrcUtl/Export.cpp) (libSceSrcUtl) - returns `0x815D0000` for a null handle and 0 for a null output; otherwise it copies the 32-bit AJM context at offset 0x9478 to the output and returns 0, without checking the magic, as firmware 13.42 does (read from disassembly). A non-null unreadable handle and a non-null unwritable output call `GuestFault_nid_no_patch`, since the console faults there.
