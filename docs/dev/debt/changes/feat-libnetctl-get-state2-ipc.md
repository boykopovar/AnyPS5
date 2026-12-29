# libSceNetCtl

## remove [sceNetCtlGetState2IpcInt]

## add Functional

- [sceNetCtlGetState2IpcInt](../../../core/libs/prx/libSceNetCtl/Export.cpp) (libSceNetCtl) - delegates directly to `sceNetCtlGetState` to report whether an IPv4 address is obtained; any distinct secondary state-2 fields or IPC error codes are not measured on a console.
