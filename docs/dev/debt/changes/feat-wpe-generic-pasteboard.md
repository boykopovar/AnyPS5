# libSceNKWebKitRequirements

## add Functional

- [WPE pasteboard](../../../core/libs/prx/libSceNKWebKitRequirements/Wpe.cpp) - `wpe_pasteboard_get_singleton`, `wpe_pasteboard_get_types`, `wpe_pasteboard_get_string` and `wpe_pasteboard_write` follow the generic in-memory pasteboard of [libwpe 1.14.0](https://github.com/WebPlatformForEmbedded/libwpe/blob/b90a8396864c9824a43838a5879f6ab01420c69e/src/pasteboard-generic.cpp), libwpe's fallback when no backend provides one; `wpe_loader_init` still throws, so none is loaded. The console backend, if any, is unknown, so whether its pasteboard reaches the system clipboard is unverified. The singleton is a zeroed 16-byte guest block and the entries live in host memory. Types are listed in byte order, a type written twice keeps its first string, and each write replaces all entries. A null or foreign pasteboard, a null type and unreadable or unwritable guest memory throw where libwpe dereferences them. Closes when: compared with the console.
