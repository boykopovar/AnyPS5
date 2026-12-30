# libScePad

## add Unknown function info

- [scePadVrControllerGetDeviceInformation](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - answers as firmware 13.40 does ([measured](https://github.com/boykopovar/AnyPS5/pull/5038#issuecomment-6408526452) with a null pointer, an unknown handle and a sleeping DualSense): `INVALID_ARG`, `INVALID_HANDLE`, then 0 with a 0x20-byte record, cleared but for the connected count, when the device is not connected. Only byte 6 (connected count, 2 in that measurement) and byte 7 (connected) are known. Not measured: the special and remote handles (read from the module), a closed standard handle, which answers like an unknown one, and `NOT_INITIALIZED` before `scePadInit`, as in the other PS VR2 Sense calls. An unwritable record returns `INVALID_ARG` as a host-safety fallback. A connected controller's record is not measured, so that call throws. Closes when: it is measured on a PS5.
