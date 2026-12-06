# libSceLibcInternal

## add Unknown function info

- [ether_aton and ether_ntoa](../../../core/libs/prx/libSceLibcInternal/Ether.cpp) (libSceLibcInternal) - read caller strings and address structures via `GuestCopyIn_nid_no_patch`, returning null without modifying `errno` on unreadable non-null pointers as a host-safety fallback where FreeBSD and the console fault.
