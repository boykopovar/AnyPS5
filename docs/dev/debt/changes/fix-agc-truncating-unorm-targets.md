# libSceAgcDriver

## add Functional

- [unorm color targets with ROUND_MODE](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - a draw that blends into a target with `CB_COLOR_INFO.ROUND_MODE` set stores the rounded result, because Vulkan's blending rounds. SNORM and SRGB targets ignore the bit. Without blending, the pixel shader truncates each export to `floor(clamp(v, 0, 1) * max) / max` for the 8, 16, 10_10_10_2, 5_6_5 and 1_5_5_5 formats, on PS4 (GCN) targets too. In 5, 10 and 16-bit channels the float nearest to a step stores that step even when it is a rounding error below it. That rule is measured for 4_4_4_4 on RDNA2 (gfx1036), not for these formats, not on GCN hardware and not on the console
