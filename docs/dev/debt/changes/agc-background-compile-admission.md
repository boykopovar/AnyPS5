# libSceAgcDriver

## add Functional

- [Background compile admission](../../../core/libs/prx/libSceAgcDriver/Execution/include/CompileBudget.hpp) (libSceAgcDriver) - the memory estimate is based on NVIDIA compute builds. The foreground allowance never shrinks after a large build, and the memory check can defer smaller builds when all background slots are occupied by waiting jobs. Without a host headroom reading, as on macOS, background builds are bounded only by the SPIR-V byte limit (`APS5_BACKGROUND_COMPILE_KIB`, 8192 KiB when unset; on NVIDIA's proprietary driver within a quarter of the hardware threads), by `APS5_BACKGROUND_COMPILE_BUILDS` when it is set, and by any measured job limit. Closes when: compile memory is measured per vendor and platform and the allowance tracks pending builds.
