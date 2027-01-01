# libSceCamera

## change [sceCameraChangeAppModuleState]

- [sceCameraChangeAppModuleState](../../../core/libs/prx/libSceCamera/Export.cpp) - names and NIDs match the [PS5 3.20 inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceCamera.c); measured on a PS5 Pro payload process (13.60): answers `SCE_CAMERA_ERROR_MBIS_ACCESS_DENIED` (0x809B0080) for first argument 0 and `SCE_CAMERA_ERROR_MBIS_FATAL` (0x809B00FF) for 1, 2, 3, -1 - the mbus control failure codes from `sceMbusAcquireControlWithState2`; declared with the measured int parameter and returns those constants.
