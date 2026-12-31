# libSceNpManager

## change sceNpRegisterStateCallbackForToolkit

- [sceNpRegisterStateCallbackForToolkit, sceNpUnregisterStateCallbackForToolkit](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - not measured on a PS5: one toolkit slot is kept apart from the state callbacks, as [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/98ef621decb6a35dba62e367a8a89186f5d49dcc/src/core/libraries/np/np_manager.cpp#L1049-L1066) does. Registering overwrites the slot unchecked and marks the notification pending; unregistering clears it, cancelling a pending notification, and an empty slot returns `CALLBACK_NOT_REGISTERED`. The next `sceNpCheckCallback` delivers one `(user, SIGNED_OUT, user data)` call, as that source's [dispatcher](https://github.com/shadps4-emu/shadPS4/blob/98ef621decb6a35dba62e367a8a89186f5d49dcc/src/core/libraries/np/np_manager.cpp#L953-L954) does; a null callback is never called, and offline no further toolkit state change is produced.
