# libSceFontGs.native

## add Functional

- [sceFontGraphicsAgcDrawupFillTextureImage and sceFontGraphicsAgcDrawupFillTexturePattern](../../../core/libs/prx/libSceFontGs.native/Export.cpp) (libSceFontGs.native) - a non-null surface is copied with `GuestCopyIn_nid_no_patch` and the tag, head, initialized and busy fields are checked from that host copy; the drawup record state at +0x10 is stored with `GuestCopyOut_nid_no_patch`. An unreadable surface or an unwritable record calls `GuestFault_nid_no_patch` with `errno` preserved, since the firmware reads and writes those pointers unchecked. Not measured on a console.
