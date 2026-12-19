# libSceMouse

## remove [sceMouseDisconnectAll, sceMouseVirtualDeviceAddDevice, sceMouseVirtualDeviceDeleteDevice and sceMouseVirtualDeviceGetCursor]

## add Functional

- [sceMouseDisconnectAll, sceMouseVirtualDeviceAddDevice, sceMouseVirtualDeviceDeleteDevice and sceMouseVirtualDeviceGetCursor](../../../core/libs/prx/libSceMouse/InventoryExports.cpp) (libSceMouse) - signatures and checks follow @BunnyFl's firmware 13.42 disassembly in #21858, not a console. DisconnectAll clears the modelled connection and waiting samples; the console calls its /dev/hid ioctl instead. AddDevice refuses null arguments and byte 4 of its parameter with 0x803B0001, then throws at the driver ioctl; DeleteDevice and GetCursor throw at the driver ioctl after their initialization and null checks. An unreadable AddDevice parameter returns MOUSE_ERROR_INVALID_ARG as a host-safety fallback.
