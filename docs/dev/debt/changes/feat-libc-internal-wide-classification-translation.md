# libSceLibcInternal

## add Functional

- [wctype, iswctype, wctrans and towctrans](../../../core/libs/prx/libSceLibcInternal/WideCharacterTables.cpp) (libSceLibcInternal) - follow the PS5 13.40 descriptor measurement (#30772) and fixed C-locale table layout (#20838) without locale selection or general Unicode handling. Unsupported inputs and broader firmware behavior are unmeasured on console: unknown, over-length, or unreadable property names (beyond 6/7-byte tokens plus NUL via `CopyGuestString_nid_no_patch`) return 0; invalid classifier descriptors (including 0 and out-of-range masks) return 0; unsupported transform descriptors return the character unchanged. Unlike `libc` (`wctype` masks), these exports use table indices and remain separate from #19434 `_Iswctype`/`_Towctrans` forwards.
