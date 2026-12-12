# libSceAgcDriver

## add Functional

- [Background compile admission](../../../core/libs/prx/libSceAgcDriver/Execution/include/CompileBudget.hpp) (libSceAgcDriver) - the memory estimate is based on NVIDIA compute builds. The foreground allowance never shrinks after a large build, and the memory check can defer smaller builds when all background slots are occupied by waiting jobs. Without a host headroom reading, as on macOS, background builds are bounded only by the build-count limit and any measured job limit. Closes when: compile memory is measured per vendor and platform and the allowance tracks pending builds.
