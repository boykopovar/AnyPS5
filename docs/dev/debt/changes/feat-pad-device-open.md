# libScePad

## change [scePadOpenExt2, scePadDeviceOpen, scePadGetDataInternal]

- [scePadOpenExt2, scePadGetDataInternal](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - argument registers recovered (a `uint8_t`-port internal read into `PadData`). The internal read's behaviour for a withdrawn pad is unknown; shadPS4 stubs both as empty. Both still throw.

## add Unknown function info

- [scePadDeviceOpen](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - follows firmware 12.70 `libScePad.sprx` disassembly (not a console): without initialization returns `0x80920005`, then claims the first of 24 device slots under a lock and returns `0x80920004` when none is free. The driver `ioctl` and `MbusAddHandleByDeviceId` answers are unmodelled, so it throws there instead. Slots stay claimed because the close path is not implemented, where the firmware clears them when the driver call fails or the device closes.
