# libSceNKWebKit

## add Functional

- [`WebCore::TiledBackingStore::mapToContents` guest pointer behaviour](../../../core/libs/prx/libSceNKWebKit/src/TiledBackingStore.cpp) (libSceNKWebKit) - the console's behaviour for an unreadable store or rect is unmeasured; the export reads the 4-byte `contentsScale` at offset 124 and the 16-byte `IntRect` through `GuestArenaPrepareHostRead_nid_no_patch`/`GuestReadable_nid_no_patch`/`GuestCopyIn_nid_no_patch` and throws `std::invalid_argument` when unreadable, preserving `errno`. Closes when: console behavior for invalid guest pointers in `mapToContents` is verified on hardware.
