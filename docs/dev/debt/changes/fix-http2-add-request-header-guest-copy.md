# libSceHttp2

## add Functional

- [sceHttp2AddRequestHeader](../../../core/libs/prx/libSceHttp2/Export.cpp) (libSceHttp2) - copies guest `name` and `value` strings through `CopyGuestString_nid_no_patch` with a 65536-byte limit while preserving `errno`, returning `0x817B11FE` (`ERROR_INVALID_VALUE`) for unmapped, unreadable, unterminated or oversized pointers (and leaving existing headers unchanged when `value` fails to copy); the 65536-byte limit and checking `name` readability before validating `id` are host-safety fallbacks, and console behaviour on bad memory is unmeasured. Closes when: measured on a PS5.
