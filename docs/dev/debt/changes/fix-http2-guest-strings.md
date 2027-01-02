# libSceHttp2

## add Functional

- [libSceHttp2 guest string inputs](../../../core/libs/prx/libSceHttp2/Export.cpp) (libSceHttp2) - console behaviour on unmapped, unreadable, unterminated or oversized `method`, `url`, `user_agent` and `name` strings is unmeasured, and the 65536-byte limit (including the terminating NUL) and checking `name` readability before validating `id` in `sceHttp2RemoveRequestHeader` are host-safety fallbacks. `sceHttp2CreateRequestWithURL`, `sceHttp2CreateTemplate`, `sceHttp2WebSocketCreateRequest` and `sceHttp2RemoveRequestHeader` copy guest strings outside `g_handlesMutex` through `CopyGuestString_nid_no_patch` with `errno` preserved, returning `0x817B11FE` (`ERROR_INVALID_VALUE`), or `0x80433060` (`ERROR_INVALID_URL`) for `sceHttp2WebSocketCreateRequest`, on bad-string failure (allocation failure throws `std::bad_alloc`); the first three revalidate the parent handle afterward. Closes when: measured on a PS5.
