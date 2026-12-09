# libScePad

## add Functional

- [VrController exports](../../../core/libs/prx/libScePad/Export.cpp) - `scePadVrControllerSetVibration`, `SetVibrationMode`, `ReadCombinedState`, `GetDeviceInformation`, `Read`, `ReadState`, `GetTriggerEffectState(s)`, `SetTriggerEffect(s)` and `GetPhysicalUsbConnectionStatus` answer `PAD_ERROR_NOT_INITIALIZED` before `scePadInit` and `PAD_ERROR_INVALID_HANDLE` afterwards; a null output is `PAD_ERROR_INVALID_ARG`. No VR controller handle is opened by this implementation, so no VR hardware, report or trigger state is emulated. The normal `ReadExt`, `SetFeatureReport`, `OutputReport` and `GetFeatureReport` still throw. Closes when: a VR controller is emulated or the answer is measured on a PS5.
