# libSceFontGs.native

## add Functional

- [sceFontGraphicsAgcDrawupFillTextureImage and sceFontGraphicsAgcDrawupFillTexturePattern](../../../core/libs/prx/libSceFontGs.native/Export.cpp) (libSceFontGs.native) - a non-null surface is copied with `GuestCopyIn_nid_no_patch` through the tag at +0x0d first, then the remaining bytes through +0x3c only after the tag and head checks pass; initialized and busy are checked from that host copy. The drawup record state at +0x10 is stored with `GuestCopyOut_nid_no_patch`. An unreadable surface prefix or tail, or an unwritable record, calls `GuestFault_nid_no_patch` with `errno` preserved, since the firmware reads and writes those pointers unchecked. Not measured on a console.
