# libSceUsbd

## add Functional

- [sceUsbdSubmitTransfer](../../../core/libs/prx/libSceUsbd/Export.cpp) (libSceUsbd) - the transfer, and its iso packet descriptors, are copied through `GuestCopyIn_nid_no_patch` before they are validated or used, keeping `errno`; returning `SCE_USBD_ERROR_INVALID_ARG` (`0x80240002`) for a non-null transfer that cannot be read is a host-safety fallback, not measured on a console.
