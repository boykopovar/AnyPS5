# libSceNpCommerce

## change [sceNpCommerceDialogGetResult]

- [sceNpCommerceDialogGetResult](../../../core/libs/prx/libSceNpCommerce/Export.cpp) (libSceNpCommerce) - Firmware 13.42 checks only for null and accesses the non-null structure directly (read from disassembly, not measured on a console), so a null pointer returns `COMMON_DIALOG_ERROR_ARG_NULL` and an inaccessible non-null pointer calls `GuestFault_nid_no_patch`.
