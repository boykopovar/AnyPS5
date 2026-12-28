# libScePad

## change [scePadIsDS4Connected, scePadIsBlasterConnected and scePadIsMoveConnected]

- [scePadIsDS4Connected, scePadIsBlasterConnected and scePadIsMoveConnected](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - `scePadGetControllerType`, `scePadGetInfo` and `scePadGetControllerInformation` still report a DualSense regardless of `deviceKind`, while `scePadIsDS4Connected` checks `Pad::DeviceKind(port) == PAD_DEVICE_TYPE_DUAL_SHOCK_4` on an initialized, connected, non-special handle, so callers that query both may see contradicting controller types. `scePadIsBlasterConnected` and `scePadIsMoveConnected` still answer `false` for any handle. The console's answer for an invalid handle is not measured.
