# libSceMove

## change [sceMoveIsReproductionModel, sceMoveReadStateRecentForTracker, sceMoveSetExtensionPortOutput, sceMoveSetLightSphereForTracker, sceMoveWriteCalibrationInfo]

- [sceMoveIsReproductionModel, sceMoveReadStateRecentForTracker, sceMoveSetExtensionPortOutput, sceMoveSetLightSphereForTracker, sceMoveWriteCalibrationInfo](../../../core/libs/prx/libSceMove/Export.cpp): follow firmware 13.42 ([reading](https://github.com/boykopovar/AnyPS5/issues/21752#issuecomment-6932806153), disassembly only, not a console run), returning 0x80EE0001 before `sceMoveInit`. `SetLightSphereForTracker` and `ReadStateRecentForTracker` forward with tracker flags. `SetExtensionPortOutput(handle, data)` and `WriteCalibrationInfo(handle, info)` refuse null pointers (0x80EE0003), unknown handles (0x80EE0004), and answer 1 with no controller. `IsReproductionModel(handle)` returns 0x80EE0006 for an unknown handle and false (0) for an open handle: no Move is connected here, so no handle holds a reproduction model; like `scePadIsMoveReproductionModel`, the answer is this host's choice, not a console measurement.

## change a null data array is accepted for SDK versions through 0x03ffffff

- [sceMoveReadStateRecent](../../../core/libs/prx/libSceMove/Export.cpp): a null data array is accepted for SDK versions through 0x03ffffff and rejected from 0x04000000 on, as the native module does; the count pointer and a nonnegative timestamp are required for every version. An unknown handle returns 0x80EE0004 with `*count` set to 0, as firmware 13.42 does ([reading](https://github.com/boykopovar/AnyPS5/issues/21752#issuecomment-6932806153)); `ReadStateRecentForTracker` shares the path. Connected state records and device-service failures remain unimplemented.
