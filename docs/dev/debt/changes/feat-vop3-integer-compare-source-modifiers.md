# shader

## add Functional

- [VOP3 integer compare source modifiers](../../../core/shader/recompiler/RdnaDecoder/src/RdnaVectorOpDecoder.cpp) - the PS5's gfx1013 is not measured. On the VOP3 forms of the 16-, 32- and 64-bit signed and unsigned integer compares that write an SGPR (`v_cmp_*_e64`), `neg` and `abs` change the sign bit of the operand's width (bit 15, 31 or 63): `neg` flips it, `abs` clears it, both set it, on unsigned compares too. Measured on RDNA2 (gfx1036, AMD Windows driver 32.0.21045.29003) through the [hardware oracle](../HW_ORACLE.md) on VGPR sources, in wave32 and wave64, for `lt` of every width, `gt` of i16, u16, i32, u32 and i64, `eq` of i32 and u32, and `ge` of i32. The other compares (`le`, `ne`, the remaining `eq` and `ge`, `gt_u64`), SGPR sources, inline and literal constants, and `neg` on both sources or `abs` with `neg` on src1 follow the same rule without a measurement. The `v_cmpx_*` forms, which write EXEC, still drop `abs` and throw on `neg`.
