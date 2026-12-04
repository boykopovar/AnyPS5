# libSceAgcDriver

## add Functional

- [Background compile admission](../../../core/libs/prx/libSceAgcDriver/Execution/include/CompileBudget.hpp) (libSceAgcDriver) - the memory estimate is based on NVIDIA compute builds. The foreground allowance never shrinks after a large build, and the memory check can defer smaller builds when all background slots are occupied by waiting jobs. Platforms without a headroom reading defer builds to first use. Closes when: compile memory is measured per vendor and platform and the allowance tracks pending builds.
