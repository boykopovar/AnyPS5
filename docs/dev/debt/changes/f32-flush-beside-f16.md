# shader

## change [v_fma_f64 and v_div_fmas_f64]

- [v_fma_f64 and v_div_fmas_f64](../../../core/shader/recompiler/SpirvBackend/src/SpirvAlu/SpirvAluEmitterFloat64.cpp) may lose f64 subnormals without `DenormPreserve 64`. Shaders request it with `shaderDenormPreserveFloat64` and [denormal mode independence](https://docs.vulkan.org/refpages/latest/refpages/source/VkShaderFloatControlsIndependence.html) of `ALL`, or `32_BIT_ONLY` with `shaderDenormPreserveFloat16` (both modes together). If the paired 16-bit mode disables hardware f32 flushing, shaders using that flush omit both modes. Only the generated SPIR-V has been checked for this case. `agc_driver_f64_fma_subnormals` skips if the device lacks preserve support and flushes f64 subnormals. On RDNA2 (gfx1035), with f64 denormals kept, a subnormal operand or result rounds once as in IEEE 754 fusedMultiplyAdd, measured at IEEE=0 and IEEE=1 with VCC clear and set for `v_div_fmas_f64`.
