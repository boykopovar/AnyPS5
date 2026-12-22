# libSceHmd

## change [libSceHmd]

- [libSceHmd](../../../core/libs/prx/libSceHmd/Export.cpp) implements only the disconnected-headset path: initialization succeeds, device queries report `NotDetected`, and opening a device returns `DeviceDisconnected`. Firmware 13.42 checks only for null and stores directly (read from disassembly, not measured on a console), so an unwritable non-null pointer in `sceHmdGetDeviceInformation` and `sceHmdInternalGetDeviceStatus` calls `GuestFault_nid_no_patch`, while a null pointer returns `ParameterNull`. Unreadable non-null parameter pointers in `sceHmdInitialize`, `sceHmdInitialize315`, `sceHmdGet2dVrCommand` and `sceHmdDistortionGet2dVrCommand` return `ParameterNull` as a host-safety fallback; console fault behaviour for those input reads is unmeasured. Headset support, tracking, rendering and additional HMD exports are not implemented; SDK-level ABI compatibility and in-game behaviour remain unverified.
