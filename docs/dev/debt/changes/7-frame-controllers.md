# libSceAgcDriver

## add Functional

- [Steam Frame controllers as PS VR2 Sense](../../../core/libs/prx/libSceAgcDriver/Execution/src/OpenXr.cpp) (libSceAgcDriver) - `XR_VALVE_frame_controller_interaction` is not in the public OpenXR headers; its profile and input paths come from SteamVR's own binding files. The mapping is chosen: the left D-pad and the right X and Y act as the left Square and Triangle, the bumpers and triggers as L2 and R2 and the grips as L1 and R1. There is no Create button, as the title ignores every other bit
