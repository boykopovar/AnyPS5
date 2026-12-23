# libSceUsbStorage

## add Functional

- [the directory argument](../../../core/libs/prx/libSceUsbStorage/Export.cpp) (libSceUsbStorage) - the console answer for an unreadable or over-long directory string is unmeasured. Such a string throws `<export>: an unreadable directory is not implemented` through `CopyGuestString_nid_no_patch`, which scans `0x10000` = 65536 bytes, so a string not NUL-terminated within 65536 bytes throws; `libSceContentExport` scans `MaximumCheckedPathLength + 1` = 0x10001 bytes, so a 65536-character path is refused here. Closes when: measured on a PS5
