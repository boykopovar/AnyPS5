# shader

## add Functional

- [Clamp and destination op_sel of the f16 packs](../../../core/shader/recompiler/Translation/src/ConvertInstructions.cpp) are not measured on the PS5's gfx1013. `v_pack_b32_f16` with clamp limits each half to [0, 1] after its flush and quieting: a negative half, -0 included, gives +0, a half above 1.0 gives 1.0, and a NaN gives +0 with DX10_CLAMP set and is kept otherwise. The destination op_sel bit of `v_pack_b32_f16`, `v_cvt_pknorm_i16_f16` and `v_cvt_pknorm_u16_f16` writes the low half of the result to the high half and zeroes the low half. Measured on RDNA2 (gfx1036, AMD Windows driver 32.0.21045.29003 through HIP) at IEEE 0 and 1 and DX10_CLAMP 0 and 1, over 8,192 random half pairs per mode in f16 denormal modes 0 and 3 and 256 pairs of 16 halves in all four.
