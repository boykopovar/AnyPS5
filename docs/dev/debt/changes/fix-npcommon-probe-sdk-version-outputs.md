# libSceNpCommon

## add Unknown function info

- [SDK version outputs](../../../core/libs/prx/libSceNpCommon/Export.cpp) - `sceNpGetSdkVersion`, `sceNpGetNavSdkVersion` and [sceNpGetSdkVersionUInt](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) build the version on the host and write it with one checked guest write, with `errno` preserved. `sceNpGetSdkVersion` and `sceNpGetNavSdkVersion` call `GuestFault_nid_no_patch` for a null or unwritable output, since the console module writes there without checking the pointer (see their entries). `sceNpGetSdkVersionUInt` returns without writing for a null output and writes nothing for an output pointing at unmapped memory; the console's handling of such pointers was not measured for it.
