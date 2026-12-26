# libSceNetCtl

## change reads only the four-byte size field before host discovery

- [sceNetCtlGetNatInfo](../../../core/libs/prx/libSceNetCtl/Export.cpp) (libSceNetCtl) - reads only the four-byte size field before host discovery and copies the complete result back through checked guest access. An unreadable or unwritable non-null pointer returns `SCE_NET_CTL_ERROR_INVALID_ADDR` as a host-safety fallback, while a PS5 (firmware 11.60, payload process, two runs) raised signal 11 for the unmapped address 0x10. It returned 0x80412101 before `sceNetCtlInit`; here the library counts as initialized from the start, so the call goes on without `sceNetCtlInit`. After `sceNetCtlInit` it returned 0x80412111 for the sizes 0, 4, 8, 12 and 20 with the block untouched, and 0x80412107 for null, as here. Protected or partly writable blocks and a title process were not measured. The copy helpers preserve the caller's host `errno`.
