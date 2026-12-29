# libSceUsbStorage

## change [sceUsbStorageUnregisterCallback]

- [sceUsbStorageUnregisterCallback, sceUsbStorageUnregisterCallbackForMapAvailable, sceUsbStorageUnregisterCallbackForMapUnavailable](../../../core/libs/prx/libSceUsbStorage/Export.cpp) (libSceUsbStorage) - whether the console's unregistration waits for a callback that is running is unknown. Here it waits, except when called from inside a callback, so a callback must not wait on a thread that is unregistering. Closes when: measured on a PS5
