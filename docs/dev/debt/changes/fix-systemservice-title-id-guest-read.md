# libSceSystemService

## add Functional

- [sceSystemServiceGetAppId and sceLncUtilIsAppLaunched](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - the title ID is read one byte at a time through `GuestCopyIn_nid_no_patch`, up to the 10-byte buffer and stopping at the terminator, with the caller's `errno` preserved, instead of being read by `strlen` in the host. An unreadable title ID calls `GuestFault_nid_no_patch`, since the firmware reads the pointer unchecked and faults on it; not measured on a console. A title ID that is not terminated within those 10 bytes is rejected without reading past them.
