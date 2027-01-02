# libSceVideoOut

## add Functional

- [sceVideoOutSetContentType, sceVideoOutSetContentDynamicRange](../../../core/libs/prx/libSceVideoOut/InventoryExports.cpp) (libSceVideoOut) - a null record still returns VIDEO_OUT_ERROR_INVALID_ADDRESS; an unreadable 0x40-byte record, a record that crosses an unmapped page, or a valid record whose written byte is unwritable calls GuestFault_nid_no_patch. Console behaviour on those pointers is unmeasured.
