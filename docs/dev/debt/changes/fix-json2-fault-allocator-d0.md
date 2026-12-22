# libSceJson2

## change [_ZN3sce4Json12MemAllocatorD0Ev]

- [_ZN3sce4Json12MemAllocatorD0Ev](../../../core/libs/prx/libSceJson2/InventoryExports.cpp) (libSceJson2) - NID `ypazoTrKYhE`; the deleting base allocator destructor traps in the reference. This invalid destruction path calls `GuestFault_nid_no_patch`.
