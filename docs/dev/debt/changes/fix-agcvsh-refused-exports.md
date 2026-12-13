# libSceAgcVsh

## change 23 more exports whose firmware Vsh bodies are the same reporter trap

- [Reporter traps](../../../core/libs/prx/libSceAgcVsh/Export.cpp) (libSceAgcVsh) - the 24 exports whose Vsh bodies are the reporter trap throw `<name>() is not allowed to be called from agc vsh.` from `AgcVshTrap_nid_no_patch` in [VshTraps.hpp](../../../core/libs/prx/libSceAgc/include/VshTraps.hpp) instead of running the shared `libSceAgc` body, as the firmware reports before `int 0x41`. `libSceAgc` keeps the working bodies. `sceAgcCbReleaseMem`, whose Vsh body has the trap on one path inside a longer body, still runs the shared implementation.
