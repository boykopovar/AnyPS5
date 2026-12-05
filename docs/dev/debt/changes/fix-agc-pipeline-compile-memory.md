# libSceAgcDriver

## add Functional

- [Pipeline compile memory admission](../../../core/libs/prx/libSceAgcDriver/Execution/include/CompileBudget.hpp) (libSceAgcDriver) - a compile's host memory is estimated at 448 bytes per SPIR-V byte (NVIDIA NVVM took 2.8 GB for 6.66 MB of SPIR-V; other drivers unmeasured). In-flight estimates are subtracted from measured headroom, which may already include part of them. The job memory limit is compared with this process's commit only. Graphics library parts and links reserve no estimate. macOS reports no headroom, so background compiles are not held there. A foreground compile waiting on a background build of the same pipeline gets that build's error without a retry. No memory is kept free for foreground compiles unless `APS5_COMPILE_RESERVE_MB` is set. Closes when: driver compile memory is measured per vendor and the job's total commit is read.
