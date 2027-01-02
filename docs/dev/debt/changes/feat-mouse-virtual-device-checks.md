# libSceMouse

## change [sceMouseDisconnectAll, sceMouseVirtualDeviceAddDevice, sceMouseVirtualDeviceDeleteDevice and sceMouseVirtualDeviceGetCursor]

- [sceMouseDisconnectAll and the VirtualDevice exports](../../../core/libs/prx/libSceMouse/InventoryExports.cpp) (libSceMouse) - once their checks pass, all four throw: the `/dev/hid` ioctl is not modelled, so driver results, the `out` and cursor layouts and unknown-id answers are unread. Deviation: `DisconnectAll` tests the initialized flag, but firmware tests only the descriptor, which `sceMouseMbusInit` alone can open (it throws here). Checks follow the [13.42](https://github.com/boykopovar/AnyPS5/issues/21858#issuecomment-6939995845) and [9.20](https://github.com/boykopovar/AnyPS5/issues/21858#issuecomment-7091760846) disassembly readings, not a console. `AddDevice` returns `0x803B0001` for a non-zero byte at `param+4`; an unreadable `param` calls `GuestFault_nid_no_patch`.
