# libSceAudioIn

## change [sceAudioInVmicCreate]

- [sceAudioInVmicCreate](../../../core/libs/prx/libSceAudioIn/Export.cpp) (libSceAudioIn) - 4.03 runs sceAudioInInit, opens the /vmicDdShmAin shared object and /vmicDdEvfAin event flag (0x80260100 when unavailable), validates len and freq like the open path, then creates the vmic channel through the service and notifies sceMbusNotifyDriverEvent. Vmic handles live in a separate 0x0004xxxx space. The host opens the vmic shared object and event flag through the host kernel and returns 0x80260100 when either is unavailable, as on every host; len and freq are validated after those opens, then the service tail throws.
