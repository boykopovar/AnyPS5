# libSceAgcDriver

## add Functional

- [SINT color targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - whether the console's CB converts or blends a raw 32-bit export into an SINT channel is not measured. Here a raw 32-bit export (`32_R`, `32_GR`, `32_AR`, `32_ABGR`) into an `R32_SINT` target passes as its bits through the `Sint` packing, retyped to an `int4` output with the blend dropped, since Vulkan defines blending only for float, UNORM, SNORM and sRGB formats; the execution test draws `32_R` and `32_ABGR` into `R32_SINT` (tiled and linear) and reads the channel back bit for bit. `FP16_ABGR` and compressed exports into a 32-bit SINT target throw, since widening halves into signed channels is unmeasured (for UINT targets it is measured on Navi21, #11513); `UINT16_ABGR`, `UNORM16_ABGR`, `SNORM16_ABGR` and `SINT16_ABGR` exports into a 32-bit SINT target throw as well, as does a color target merge into one. Closes when: measured on a PS5.
