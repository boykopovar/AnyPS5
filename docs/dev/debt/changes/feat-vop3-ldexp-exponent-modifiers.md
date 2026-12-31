# shader

## add Functional

- [VOP3 `v_ldexp_f16` and `v_ldexp_f32` exponent modifiers](../../../core/shader/recompiler/RdnaDecoder/src/RdnaVectorOpDecoder.cpp) - the PS5's gfx1013 is not measured. `neg` and `abs` on src1, the integer exponent, change its sign bit: bit 15 of the 16-bit exponent of `v_ldexp_f16`, also for inline constants (a float constant is read as its f16 bits first), and bit 31 of the 32-bit exponent of `v_ldexp_f32`; `neg` flips it, `abs` clears it, both set it. Measured on RDNA2 (gfx1036, AMD Windows driver 32.0.21045.16010) through the [hardware oracle](../HW_ORACLE.md) in wave32. `v_ldexp_f64` and `v_trig_preop_f64` with a src1 modifier still throw (`VOP3 source modifiers are not implemented`).
