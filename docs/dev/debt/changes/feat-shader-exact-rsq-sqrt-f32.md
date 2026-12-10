# shader

## change [v_rcp_f32 and v_rcp_iflag_f32 with `APS5_EXACT_RCP`]
- [v_rcp_f32, v_rcp_iflag_f32, v_rsq_f32 and v_sqrt_f32 with `APS5_EXACT_RCP`](../../../core/shader/recompiler/SpirvBackend/src/SpirvAlu/SpirvAluEmitterFloat64.cpp) - the PS5's gfx1013 is not measured; without the switch, and for inputs or results that are not normal, they keep the driver's results. With it they round the internal value of `v_rcp_f64`, `v_rsq_f64` and `v_sqrt_f64` to 24 bits, matching every mantissa on RDNA2 gfx1036 (rcp also on gfx1031). The switch is off by default because each of these instructions becomes an integer computation. It also reaches `v_rcp_f16`, `v_rsq_f16` and `v_sqrt_f16` (rounded from the f32 result) and the pixel shader's position W input.
