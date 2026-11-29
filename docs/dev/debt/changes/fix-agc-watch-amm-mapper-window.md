# libSceAgcDriver

## add Functional

- [AMM page-state cache](../../../core/libs/prx/libSceAgcDriver/Execution/src/GuestMemory.cpp) (libSceAgcDriver) - on Windows the page-state cache still covers only the user arena, so mapper-window page queries fall back to VirtualQuery; the write tracker, owned-draw arming and CompareMapped cover the reserved AMM window
