# libSceAgcDriver

## add Functional

- [Depth bias constant across unit formats](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - float units (`0x1e9`) on D16 use a factor of 1/256. This lifts the abort in The Witcher 3 (PPSA03977), with console equivalence unmeasured. An exact Vulkan representation would need a D32F proxy. For 16-bit units (`0xf0`) on D32F, devices without exact force-unorm or float bias still use a factor of 256 when the exponent of the primitive's maximum depth is unknown. That factor is exact for depths in [0.5, 1). Clipped, unremapped draws with a single positive viewport inside one exponent interval can derive the Vulkan factor from that interval.
