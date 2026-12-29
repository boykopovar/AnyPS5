# libSceSystemService

## change [sceSystemServiceGetDisplaySafeAreaInfo guest output]

- [sceSystemServiceGetDisplaySafeAreaInfo guest output](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - an unwritable output pointer calls `GuestFault_nid_no_patch`, as the console faults on an unmapped one. A PS5 (firmware 11.60, payload process; a title process may differ) answered 0 for a valid 132-byte buffer and changed only its first 4 bytes, to the float 1.0 (the same in a second call); for an unmapped pointer (0x10) the call ended in a segmentation fault (signal 11, one run). Prototype and buffer layout (a float and 128 reserved bytes) assumed.
