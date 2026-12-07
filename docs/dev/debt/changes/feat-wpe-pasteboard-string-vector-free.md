# libSceNKWebKitRequirements

## add Functional

- [WPE pasteboard string vector free](../../../core/libs/prx/libSceNKWebKitRequirements/Wpe.cpp) - `wpe_pasteboard_string_vector_free` follows the LP64 `wpe_pasteboard_string_vector` layout, per-element release, array free via guest `free` and field clearing of [libwpe 1.14.0](https://github.com/WebPlatformForEmbedded/libwpe/blob/b90a8396864c9824a43838a5879f6ab01420c69e/src/pasteboard.c#L53-L63). Guest reads/writes and span checks preserve `errno`, clear `{nullptr, 0}` on null `strings` even when `length` is non-zero, and still free non-null `strings` when `length` is zero. Console ABI and failure behavior are unverified: `GuestFault_nid_no_patch` is called before mutating or freeing anything on a null, unreadable or unwritable `vector`, or a non-null `strings` pointer with a byte-length overflow or unreadable/unwritable element range. Closes when: compared with the console.
