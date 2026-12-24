# libSceNKWebKit

## add Functional

- [`WebCore::DisplayList::ApplyWithoutGraphicsContext` guest item type](../../../core/libs/prx/libSceNKWebKit/src/DisplayListItem.cpp) (libSceNKWebKit) - the console's behaviour for a null or unreadable `Item` passed to the vtable apply is unmeasured; the function snapshots the 1-byte `Item::type` at offset 12 with `GuestArenaPrepareHostRead_nid_no_patch`/`GuestReadable_nid_no_patch`/`GuestCopyIn_nid_no_patch`, throws `std::invalid_argument` for null/unreadable and preserves `errno` before raising the existing `NotImplemented` with the item's apply name. Closes when: console behavior for invalid `ApplyWithoutGraphicsContext` items is verified on hardware.
