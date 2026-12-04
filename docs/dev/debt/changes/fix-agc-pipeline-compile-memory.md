# libSceAgcDriver

## add Functional

- [Pipeline compile memory admission](../../../core/libs/prx/libSceAgcDriver/Execution/include/CompileBudget.hpp) (libSceAgcDriver) - compile memory costs still need measurements on non-NVIDIA drivers. In-flight estimates are subtracted from measured headroom, which may already include part of them. The Windows job memory limit is compared with this process's commit only. Graphics library links receive only the base estimate, and link-time optimization on the dedicated worker has no estimate. macOS reports no headroom and refuses background compiles. A foreground compile waiting on a background build of the same pipeline gets that build's error without a retry. Closes when: driver compile memory is measured per vendor, the job's total commit is read and graphics library link costs are accounted for.
