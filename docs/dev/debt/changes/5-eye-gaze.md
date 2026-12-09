# libSceHmd2

## add Functional

- [sceHmd2GazeGetResult and sceHmd2GazeGetResultForFoveatedRendering with an OpenXR session](../../../core/libs/prx/libSceHmd2/Export.cpp) (libSceHmd2) - with a runtime that offers `XR_EXT_eye_gaze_interaction` they report one direction in head space for both eyes and status 0; the valid flag at 0x10 and the timestamp at 0x08 of the 0x38-byte result are recovered from PPSA05666 only, and the remaining fields stay 0. In PPSA05666 the gaze lands below and to the left of the point looked at, cause unknown. While the gaze is lost the answer is 0 with the invalid direction of an unopened handle
