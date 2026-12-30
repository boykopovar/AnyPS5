# libSceHmd2

## add Silent stubs

- [sceHmd2ReprojectionBeginFrame, sceHmd2ReprojectionDisableMirroring, sceHmd2ReprojectionEnableMirroring and sceHmd2ReprojectionSetMirroringOption with an OpenXR headset](../../../core/libs/prx/libSceHmd2/Export.cpp) (libSceHmd2) - with `APS5_OPENXR` and a runtime that reports a headset they return 0 inside a reprojection session without acting on their arguments, which PPSA05666 needs to finish its PS VR2 set-up; the OpenXR runtime does the reprojection and the title's mirroring buffer is not written. `sceHmd2ReprojectionDisableVrMode` and `sceHmd2ReprojectionSetRenderConfig` act on the headset output there and answer 0. None of these console answers inside a session are measured. Outside a session they return `ReprojectionNotInitialized`, bad `sceHmd2ReprojectionSetRenderConfig` arguments return `ParameterInvalid`, and inside a session without a headset they still throw

## add Functional

- [sceHmd2Initialize, sceHmd2GetDeviceInformation and sceHmd2ReprojectionEnableVrMode with an OpenXR headset](../../../core/libs/prx/libSceHmd2/Export.cpp) (libSceHmd2) - with `APS5_OPENXR` and a runtime that reports a headset, `sceHmd2Initialize` succeeds without reading its parameter, and while the session runs the device status is 0 and `sceHmd2ReprojectionEnableVrMode` answers 0 for its two output modes. PPSA05666 opens the headset only for status 0; the other status values are not known

## change [libSceHmd2](../../../core/libs/prx/libSceHmd2/Export.cpp) has no PS VR2 runtime

- [libSceHmd2](../../../core/libs/prx/libSceHmd2/Export.cpp) has no PS VR2 runtime: without an OpenXR headset Initialize returns unsupported-feature, so normal calls never reach initialized device behavior. The reprojection session exports below answer the measured no-session behaviour; the remaining reprojection and gaze operations retain their throwing bodies. All five size/alignment queries answer measured constants. Device setup and headset tracking are not implemented.

# libSceVideoOut

## add Functional

- [sceVideoOutOpen, bus 0x20 with an OpenXR session](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - opens as handle 4 while a headset session runs; the console's handle value is not measured
- [sceVideoOutRegisterBuffers2, category 16](../../../core/libs/prx/libSceVideoOut/src/Buffer.cpp) (libSceVideoOut) - the HMD2 buffer layout is recovered from PPSA05666 only: `data` points to a record pointer and the count 2, and the image address is the first eye record's first 64 bits shifted right by 24. The second eye's record is not read; in PPSA05666 both eyes share one image
