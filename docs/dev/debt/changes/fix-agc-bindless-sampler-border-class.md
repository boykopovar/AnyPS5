# libSceAgcDriver

## add Functional

- [Table S#s](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) with clamp modes 4, 5 or 7 fault on selection: guest half-border and mirror-once border coordinate handling is not implemented, and the host modes these map to do not match RDNA2. Direct S#s keep the approximation. Unselected entries do not fault. Closes when: the three modes are emulated and measured on hardware.
