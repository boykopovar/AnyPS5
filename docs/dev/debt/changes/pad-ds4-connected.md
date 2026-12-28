# libScePad

## amend Functional

- [scePadIsDS4Connected, scePadIsBlasterConnected and scePadIsMoveConnected](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - `scePadIsDS4Connected` now checks initialization, handle validity (excluding special handles), port connection, and `Pad::DeviceKind(port) == PAD_DEVICE_TYPE_DUAL_SHOCK_4`. The other controller queries (`scePadGetControllerType`, `scePadGetInfo`, `scePadGetControllerInformation`) still report a DualSense regardless of `deviceKind`, so callers that query both may see contradicting controller types until those queries also follow `deviceKind`. `scePadIsBlasterConnected` and `scePadIsMoveConnected` still answer `false` for any handle. The console's answer for an invalid handle is not measured.
