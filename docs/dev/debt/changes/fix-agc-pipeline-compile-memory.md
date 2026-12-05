# libSceAgcDriver

## add Functional

- [Pipeline compile memory admission](../../../core/libs/prx/libSceAgcDriver/Execution/include/CompileBudget.hpp) (libSceAgcDriver) - compile memory costs still need measurements on non-NVIDIA drivers. In-flight estimates are subtracted from measured headroom, which may already include part of them. Windows job memory checks cover the immediate job and cannot inspect limits on its ancestors without job handles. Graphics library links receive only the base estimate, and link-time optimization on the dedicated worker has no estimate. macOS has no host-headroom measurement. A foreground compile waiting on a background build of the same pipeline gets that build's error without a retry. Closes when: driver compile memory is measured per vendor, limits on ancestor jobs can be inspected, graphics library link costs are accounted for and macOS measures host headroom.
