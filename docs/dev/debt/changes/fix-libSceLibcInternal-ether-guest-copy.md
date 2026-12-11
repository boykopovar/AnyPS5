# libSceLibcInternal

## add Functional

- [ether_aton and ether_ntoa](../../../core/libs/prx/libSceLibcInternal/Ether.cpp) (libSceLibcInternal) - read caller strings and address structures via `GuestCopyIn_nid_no_patch`, raising `GuestFault_nid_no_patch` on unreadable non-null guest pointers (and capping `ether_aton` scanning at 4096 bytes) while preserving `nullptr` return on null pointers.
