# libSceJsc

## add Functional

- [WTF::StringView::GraphemeClusters::Iterator::operator!= guest reads](../../../core/libs/prx/libSceJsc/src/WtfGraphemeClusters.cpp) (libSceJsc) - copies the iterator handle and the SDK-specific index field from its `Iterator::Impl` through `GuestCopyIn_nid_no_patch` with caller `errno` preserved, throwing `std::invalid_argument` on unreadable pointers. Console behaviour on unmapped iterator pointers is unmeasured.
