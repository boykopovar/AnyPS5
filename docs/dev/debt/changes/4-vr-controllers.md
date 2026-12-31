# libScePad

## add Silent stubs

- [VR controller trigger effects and vibration mode with an OpenXR session](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - on a VR handle that reads a headset controller, `scePadVrControllerSetTriggerEffect`, `scePadVrControllerSetTriggerEffects` and `scePadVrControllerSetVibrationMode` return 0 without an effect, and `scePadVrControllerGetTriggerEffectState` and `scePadVrControllerGetTriggerEffectStates` write one state record of zeros, whose size is not measured for them: OpenXR has no trigger effects

## add Functional

- [VR controllers with an OpenXR session](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - while a headset session runs, the first user's type 3 and 4 ports read the left and right controller and are always reported connected, with a chosen connection count of 2; other users' VR ports stay disconnected. The button bits are the ones PPSA05666 tests; the grip and trigger thresholds are chosen, the touch fields and angular velocity stay 0 and the acceleration stays at rest. One `scePadVrControllerSetVibration` vibrates for 100 ms. The Index controllers have no Options button. `scePadVrControllerRead` returns one sample

# libSceVrTracker2

## add Functional

- [libSceVrTracker2 with an OpenXR session](../../../core/libs/prx/libSceVrTracker2/Export.cpp) (libSceVrTracker2) - while a headset session runs, `sceVrTracker2Initialize` succeeds and `sceVrTracker2GetResult` reports the headset (0x0e010000) and the two VR pad handles. The 0x1a8-byte result layout is recovered from PPSA05666 only: a tracking state of 2 at 0x0c, the requested timestamp at 0x10, a valid flag at 0x18, two qualities of 100 at 0x1c and five poses from 0x60; velocities are left 0, and the requested timestamp is not used for prediction. `sceVrTracker2ResetLocalCoordinate` for the headset recenters on its position and yaw. Controller poses are relative to the head until the title registers the headset. The device type is ignored and the coordinate system stored without a check. The remaining exports throw, except `sceVrTracker2GetMapQuality` and those that clear a result first, which still answer not initialized

# libSceHmd2

## add Functional

- [sceHmd2GetDeviceInformation, headset fields with an OpenXR session](../../../core/libs/prx/libSceHmd2/Export.cpp) (libSceHmd2) - `hmuMount` is always 1, and the lens distance is the distance between the runtime's eye positions limited to 50 to 75 mm, or 63 mm without a head pose; these values are chosen
