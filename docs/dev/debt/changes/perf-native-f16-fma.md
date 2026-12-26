# shader

## change [Native scalar f16 NaN results]

- [Native scalar f16 NaN results](../../../core/shader/recompiler/Translation/src/FloatInstructions.cpp) (shader recompiler) - with `IEEE_MODE` set, the native `v_fma_f16`, `v_fmac_f16`, `v_fmamk_f16` and `v_fmaak_f16` (devices with `VK_KHR_shader_fma`, or whose GLSL `Fma` the startup probe `ProbeFloat16FusedFma` finds fused) rebuild a NaN result from the source bits as RDNA2 does (gfx1035, [hardware oracle](../HW_ORACLE.md)): the first NaN source quieted. The probe measures compute shaders; the graphics stages rely on the same device behaviour. The native `v_add_f16`, `v_sub_f16`, `v_subrev_f16` and `v_mul_f16` set the quiet bit of a NaN result with `IEEE_MODE` set, as gfx1035 quiets a signaling NaN source in each of them, with and without clamp and SDWA; the payload is still the driver's.
