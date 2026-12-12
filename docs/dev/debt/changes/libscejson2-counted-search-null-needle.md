# libSceJson2

## change [Counted string searches]

- [Counted string searches](../../../core/libs/prx/libSceJson2/Export.cpp) with an admitted positive count and a null needle raise `GuestFault_nid_no_patch`, since the reference dereferences the invalid pointer. Oversized and zero counts retain their verified results.
