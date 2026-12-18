# libSceNKWebKit

## add Unknown function info

- [WTF::SymbolRegistry](../../../core/libs/prx/libSceNKWebKit/src/SymbolRegistry.cpp) (libSceNKWebKit) - console ABI and behavior are unmeasured. Implements `symbolForKey`, `D1Ev` and `D2Ev` following [SymbolRegistry.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/SymbolRegistry.h) and [SymbolRegistry.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/SymbolRegistry.cpp), pinning the 16-byte `SymbolRegistry` and 48-byte `RegisteredSymbolImpl` LP64 layouts with `static_assert`. Allocates tables and symbols via `WTF::fastZeroedMalloc`, `WTF::fastMalloc` and `WTF::fastFree`, validates guest memory with `GuestCopyIn_nid_no_patch` and `GuestWritable_nid_no_patch`, and throws on null pointers, invalid registry types or corrupted tables. Closes when: compared with a console module.
