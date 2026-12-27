# libSceHttp2

## add Functional

- [sceHttp2AddRequestHeader](../../../core/libs/prx/libSceHttp2/Export.cpp) (libSceHttp2) - console behaviour on unmapped, unreadable, unterminated or oversized `name` and `value` strings is unmeasured, and the 65536-byte limit and checking `name` readability before validating `id` are host-safety fallbacks. Both strings are copied outside `g_handlesMutex` through `CopyGuestString_nid_no_patch` with `errno` preserved, returning `0x817B11FE` (`ERROR_INVALID_VALUE`) on failure without modifying existing headers when `value` fails to copy. Closes when: measured on a PS5.
