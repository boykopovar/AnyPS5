# libSceSaveData.native

## add Functional

- [sceSaveDataMount3, sceSaveDataDirNameSearch, sceSaveDataUmount2, sceSaveDataSetParam, sceSaveDataCommit](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - while uninitialized they return `0x809F0001` for usable arguments, as a PS5 (13.40) did after a failed `sceSaveDataInitialize3` ([trace](https://github.com/quer3q/ampr-emu-ng/issues/133)). The order against argument errors, the PS4 names and `sceSaveDataDirNameSearch2` are unmeasured. `sceSaveDataPrepare`, `Delete`, `GetParam`, `GetMountInfo`, `GetEventResult`, `LoadIcon`, `SaveIcon` and `SaveIconByPath` still do not check initialization.
