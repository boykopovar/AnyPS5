# libSceAgcDriver

## add Functional

- [Mesh workgroup limits](../../../core/libs/prx/libSceAgcDriver/Execution/include/MeshWorkGroupLimits.hpp) cap X at 65535 for AMD proprietary and AMD open-source drivers. RX 6700 XT on Windows advertises UINT32_MAX but indirect mesh draws above 65535 render nothing without validation errors; the tester verified that folding fixes the draw. Applying this conservative driver-family limit to AMDVLK and RDNA3 is not independently hardware-verified. NVIDIA and RADV retain their advertised limits. Closes when: affected AMD driver versions and generations are measured and the workaround can be narrowed or removed.
