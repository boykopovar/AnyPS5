# libSceAgcDriver

## add Functional

- [Pipeline compile memory admission](../../../core/libs/prx/libSceAgcDriver/Execution/include/CompileBudget.hpp) (libSceAgcDriver) - a compile's host memory is estimated at 448 bytes per SPIR-V byte using an NVIDIA NVVM measurement. In-flight estimates are subtracted from measured headroom, which may already include part of them. Windows measures the immediate job's limit and commit. Graphics library links reserve no estimate. macOS reports no headroom, so background compiles are admitted there. A foreground compile waiting on a background build of the same pipeline gets that build's error without a retry. No memory is kept free for foreground compiles unless `APS5_COMPILE_RESERVE_MB` is set. Closes when driver compile memory is measured per vendor, enclosing job limits can be measured, and graphics library link costs are accounted for.
