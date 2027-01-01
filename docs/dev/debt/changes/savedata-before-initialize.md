# libSceSaveData.native

## add Functional

- [sceSaveDataMount3, sceSaveDataDirNameSearch, sceSaveDataUmount2, sceSaveDataSetParam, sceSaveDataCommit, sceSaveDataGetMountInfo](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - while uninitialized they return `0x809F0001` for usable arguments, as a PS5 (13.40) did after a failed `sceSaveDataInitialize3` ([trace](https://github.com/quer3q/ampr-emu-ng/issues/133)). `sceSaveDataGetMountInfo` is not in that trace; a PS5 (12.40, payload process) answered it the same before initialization ([report](https://github.com/project-oops/obSCEne/blob/de5efc406319ade18df00654025494804405a7fb/reports/hardware/report-20261014-004800.log#L8066)). The order against argument errors, the PS4 names and `sceSaveDataDirNameSearch2` are unmeasured. `sceSaveDataPrepare`, `Delete`, `GetParam`, `GetEventResult`, `LoadIcon`, `SaveIcon` and `SaveIconByPath` still do not check initialization.
