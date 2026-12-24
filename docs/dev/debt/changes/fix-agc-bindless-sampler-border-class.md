# libSceAgcDriver

## add Functional

- [Table S#s](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) with clamp modes 4, 5 or 7 fault on selection: guest half-border and mirror-once border coordinate handling is not implemented, and the host modes these map to do not match RDNA2. Direct S#s keep the approximation. Unselected entries do not fault. Closes when: the three modes are emulated and measured on hardware.

## add Opt-in draw paths

- [Bindless heap borders](../../../core/libs/prx/libSceAgcDriver/Graphics/src/BindlessResolvers.cpp) (`APS5_BINDLESS_IMAGES=1`) - refuses border color table reads, table samplers using opaque black or clamp modes 4, 5 or 7, and table samplers using opaque white on formats other than native four-component views with component-only swizzles. A stencil-plane border is also refused when the host view's numeric class disagrees with the shader's mode. The out-of-range components other than red for one- to three-component, converted and depth-bits images are unverified on RDNA2. Closes when: the refused cases are supported and the out-of-range components are measured on hardware.
