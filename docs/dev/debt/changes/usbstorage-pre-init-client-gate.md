# libSceUsbStorage

## add Functional

- [sceUsbStorage entry points](../../../core/libs/prx/libSceUsbStorage/Export.cpp) - a payload process on a PS5 (firmware 13.60) with a USB stick attached answers every one of them 0x80f40009 ("client is not valid") until sceUsbStorageInit succeeds; sceUsbStorageIsExist answers false without writing its output. sceUsbStorageInit(NULL) never returns in that process, so the initialized console answers, the device table and the mount behaviour stay unmeasured. The host now answers 0x80f40009 until sceUsbStorageInit succeeds.