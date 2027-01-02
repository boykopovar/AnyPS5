# libSceAgcDriver

## add Functional

- [PS4 draw registers](../../../core/libs/prx/libSceAgcDriver/Execution/src/Pm4.cpp) (libSceAgcDriver) - what the console draws for a PS4 `NUM_INSTANCES` of 0 was not measured. It draws one instance, following shadPS4 (`VgtNumInstances::NumInstances`). `SET_CONFIG_REG` is accepted only in a PS4 stream and only where its offset reaches the context registers (0x8000-0x83ff), as MediEvil (CUSA12982) does for `VGT_INDX_OFFSET`; other config registers throw.
