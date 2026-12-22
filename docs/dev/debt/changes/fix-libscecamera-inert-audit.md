# libSceCamera

## remove [sceCameraSetTrackerMode, sceCameraSetRegister, sceCameraSetVideoSyncInternal

## remove [sceCameraInitializeRegistryCalibData, sceCameraSetCalibData]

## remove [sceCameraSetProcessFocusByHandle, sceCameraSetProcessFocus]

## change [sceCameraDeviceOpen, sceCameraSetAttributeInternal]

- [sceCameraDeviceOpen and sceCameraSetAttributeInternal](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - correct as `return 0`: in the 13.60 module (see The 13.60 libSceCamera module below) both bodies, at `0x9f20` and `0x9f30`, are `xor eax, eax; ret`. They read no argument and do nothing on the console either, so the parameter lists stay unknown and do not matter. This agrees with shadPS4, which marks both as stubbed on the console itself.

## change [sceCameraAudioClose, sceCameraAudioGetData, sceCameraAudioGetData2, sceCameraAudioReset]

- [sceCameraAudioGetData and sceCameraAudioGetData2](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - follow [shadPS4's camera_audio.cpp](https://github.com/shadps4-emu/shadPS4/blob/0614ce324be092791b758d79f93d9f1ca5b10a81/src/core/libraries/camera/camera_audio.cpp#L9-L43) with no camera attached, as the rest of the library does: they answer 0, and refuse a null buffer with `SCE_CAMERA_ERROR_PARAM` and write nothing, where shadPS4 notes the console answers 0 while failing internally. Returning `SCE_CAMERA_ERROR_PARAM` when probing 1 byte via `GuestCopyIn_nid_no_patch` fails on an inaccessible non-null pointer is an unverified host-safety choice. Not measured on a console

## change [sceCameraGetDeviceInfo, sceCameraGetProductInfo, sceCameraGetRegistryInfo, sceCameraGetMmapConnectedCount, sceCameraGetCalibDataFromDevice, sceCameraGetCalibrationData and sceCameraAudioOpen]

- [sceCameraGetDeviceInfo, sceCameraGetProductInfo, sceCameraGetRegistryInfo, sceCameraGetMmapConnectedCount and sceCameraGetCalibrationData](../../../core/libs/prx/libSceCamera/src/Device.cpp) (libSceCamera) - report a missing device with the errors from shadPS4's camera_device.cpp, camera_config.cpp and [camera_calibration.cpp](https://github.com/shadps4-emu/shadPS4/blob/396c2a09a38d22eaa02aab32c1967263dceab95f/src/core/libraries/camera/camera_calibration.cpp). Not measured on a console. Closes when: a host camera is exposed to guests.

## change [sceCameraWaitForEveReady, sceCameraSetUacModeInternal]

- [sceCameraWaitForEveReady](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - returns 0 at once. In the 13.60 module (`0x8140`) it polls the camera driver's device status (ioctl `0xc00c8e2d` before an open, the mapped status area after one) up to 30 times, 100 ms apart, and answers 0 once the status says ready, `0x802e0011` for a PS Camera mode, `0x802e000a` after 30 tries, or the failed ioctl's own value. A PS5 Pro payload process on 13.60 measured 0, so its driver reported ready; the host has no camera driver to ask. Closes when: a host camera or headset driver answers that status.

## change [sceCameraSetAppModuleFocus]

- [sceCameraSetAppModuleFocus](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - returns `SCE_CAMERA_ERROR_MBIS_ACCESS_DENIED` (`0x809B0080`) and writes nothing. In the 13.60 module (`0x240`) it only forwards its first argument to `sceMbusSetCameraAppModuleFocus` after the module's one-time mbus setup and returns that answer; the second argument is never read. A PS5 Pro payload process on 13.60 measured `0x809B0080` for 0 and 1. A title process may be granted the focus instead; that answer is unmeasured, and this library's `sceMbusSetCameraAppModuleFocus` throws. Closes when: libSceMbus implements `sceMbusSetCameraAppModuleFocus`, so this forwards to it.

## add Silent stubs

- [sceCameraSetUacModeInternal](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - returns 0 and reads nothing. In the 13.60 module (`0x7030`) it opens `/dev/camera`, passes its `int` argument with ioctl `0xc0088e09`, closes the device and returns the ioctl's answer, or `SCE_CAMERA_ERROR_NOT_CONNECTED` (`0x802E0010`) if the open or the ioctl fails. A PS5 Pro payload process on 13.60 measured 0, so the driver accepted it; the USB audio mode it sets has no device here. Closes when: a host camera with a USB audio function is exposed to guests.

- [sceCameraAudioOpen](../../../core/libs/prx/libSceCamera/src/Device.cpp) (libSceCamera) - returns `SCE_CAMERA_ERROR_FATAL` (`0x802E00FF`), as shadPS4's camera_audio.cpp does. In the 13.60 module (`0x70d0`) it returns `SCE_CAMERA_ERROR_NOT_CONNECTED` when `sceKernelIsCronos` answers nonzero; otherwise it maps the camera audio area from the `/dev/camera` descriptor and answers `0x802E00FF` when that map fails, which is what a host without a camera device gives. Which `sceKernelIsCronos` answer a title sees is not known, and that export throws here. Closes when: a host camera with audio is exposed to guests.

## add Functional

- [The 13.60 libSceCamera module](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - the decisions that cite it come from own disassembly of firmware 13.60 `system/common/lib/libSceCamera.sprx`, 251,536 bytes, SHA-256 `61622796342335d38250f81e666d3e7d50f2e34668593c4b3b4d1079d23912de`, with each export found by its NID in the dynamic symbol table; the addresses given are its entry points. `0x3401c` is the module's open flag, set when `sceCameraOpen` opens the device and cleared on its close path, which `Camera::IsOpen()` stands for here. No bytes of the module are in the repository; not measured on a console.

- [sceCameraAudioClose and sceCameraAudioReset](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - correct as `return 0`. In the 13.60 module `sceCameraAudioClose` (`0x77b0`) unmaps the audio area `sceCameraAudioOpen` mapped, if any, and returns 0 either way; `sceCameraAudioReset` (`0x7850`) sends ioctl `0x80088e25` and only logs a failure. Both answer 0 whatever the driver does, and `sceCameraAudioOpen` never maps an area here.

- [sceCameraSetProcessFocus and sceCameraSetProcessFocusByHandle](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - correct as `return 0`. In the 13.60 module (`0x9f80`, `0x9f90`) both send one ioctl (`0xc0108e1f`, with the arguments and -1) and return the mutex unlock result, discarding the ioctl's answer, so the console answers 0 with or without a camera; a PS5 Pro payload process on 13.60 measured 0 for every input. The focus they would give the driver has no driver here.

- [sceCameraSetDebugStop](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - answers `SCE_CAMERA_ERROR_PARAM` for a value above 1 and 0 for 0 and 1, as the 13.60 module (`0xa250`) does: for 0 and 1 it sends ioctl `0xc0048e27`, only logs a failure and returns the mutex unlock result. The earlier 13.60 payload measurement recorded `SCE_CAMERA_ERROR_PARAM` without its inputs; the module gives that only above 1.

- [sceCameraSetVideoSync and sceCameraSetVideoSyncInternal](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - make the 13.60 module's checks (`0x8b00`, `0x8bb0`): a handle above 0, a 16-byte `SceCameraVideoSyncParameter` with `videoSyncMode` 0 or 1, no mode option (`sceCameraSetVideoSync`) or one whose `sizeThis` is 16 (`Internal`), else `SCE_CAMERA_ERROR_PARAM`; then `SCE_CAMERA_ERROR_NOT_OPEN` while no camera is open. Past those the driver answers through ioctl `0xc0108e26`, and without a host camera here they return `SCE_CAMERA_ERROR_NOT_CONNECTED` like `sceCameraStart` and the attribute setters. An unreadable parameter or option answers `SCE_CAMERA_ERROR_PARAM`, a host-safety choice. Closes when: a host camera is exposed to guests.

- [sceCameraSetCalibData, sceCameraSetCalibDataForEve and sceCameraInitializeRegistryCalibData](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - make the 13.60 module's checks (`0xa000`, `0xa3d0`, `0xa020`): a null calibration or info buffer and, for the Eve form, an id other than 3 answer `SCE_CAMERA_ERROR_PARAM`; then `SCE_CAMERA_ERROR_NOT_INIT` while no camera is open (a 13.60 payload process measured it for the plain and registry forms); `sceCameraSetCalibData` then refuses an id other than 1. Past those the driver stores the data through ioctl `0xc0088e20` or `0xc0088e2a`, and without a host camera here they return `SCE_CAMERA_ERROR_NOT_CONNECTED` like `sceCameraGetCalibDataFromDevice`. Closes when: a host camera is exposed to guests.

- [sceCameraGetCalibDataFromDevice](../../../core/libs/prx/libSceCamera/src/Device.cpp) (libSceCamera) - refuses a null buffer with `SCE_CAMERA_ERROR_PARAM` and answers `SCE_CAMERA_ERROR_NOT_INIT` while no camera is open, as the 13.60 module (`0x9ff0`) does. While one is open it answers `SCE_CAMERA_ERROR_NOT_CONNECTED`, which the module returns when the driver's ioctl `0xc0088e08` fails and shadPS4's camera_calibration.cpp returns without a camera, and writes nothing. Closes when: a host camera is exposed to guests.

- [sceCameraSetRegister, sceCameraSetTrackerMode and sceCameraOpenByModuleId](../../../core/libs/prx/libSceCamera/Export.cpp) (libSceCamera) - make the 13.60 module's checks and answer `SCE_CAMERA_ERROR_PARAM`: `SetRegister` (`0xa090`) for null data, a size above 12 or a device id other than 0x1, 0x2, 0x16, 0x30, 0xac and 0xff; `SetTrackerMode` (`0xa290`) for a mode above 1; `OpenByModuleId` (`0x8550`) for a user other than 0xff or a type or index other than 0, as `sceCameraOpen`. Past those the camera driver answers (register write, tracker mode, a device open carrying the app module id in its fifth argument), and without a host camera here they return `SCE_CAMERA_ERROR_NOT_CONNECTED`. Closes when: a host camera is exposed to guests.
