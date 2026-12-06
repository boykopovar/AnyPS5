# libSceMouse

## change [sceMouseDisconnectAll, sceMouseVirtualDeviceAddDevice, sceMouseVirtualDeviceDeleteDevice and sceMouseVirtualDeviceGetCursor]

- [sceMouseDisconnectAll, sceMouseVirtualDeviceAddDevice, sceMouseVirtualDeviceDeleteDevice and sceMouseVirtualDeviceGetCursor](../../../core/libs/prx/libSceMouse/InventoryExports.cpp) - argument registers, initialization precedence, null output checks, and the `0x803B0001` rejection for a nonzero byte at parameter offset 4 follow the [13.42 and 9.20 module readings in #21858](https://github.com/boykopovar/AnyPS5/issues/21858). Returning `MOUSE_ERROR_INVALID_ARG` for an unreadable option byte with caller errno preserved is a host-safety fallback. Calls that reach the driver still throw: disconnect effects, device IDs, output layout and cursor layout are unverified. Closes when: the HID driver operations and outputs are measured on a PS5.
