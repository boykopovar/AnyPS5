# shader

## add Functional

- [VOP3 integer compare source modifiers](../../../core/shader/recompiler/RdnaDecoder/src/RdnaVectorOpDecoder.cpp) - the PS5's gfx1013 is not measured. `neg` on the integer `f` and `t` compares throws. VOPC SDWA on 64-bit integer compares throws, as no source defines a selector on a 64-bit operand. Rule on `v_cmp_*_e64` and `v_cmpx_*_e64`: `neg` flips, `abs` clears, both set the sign bit of the operand's width (15, 31 or 63), unsigned too. Measured on gfx1036 (driver 32.0.21045.29003, [hardware oracle](../HW_ORACLE.md)) for `lt`, `eq`, `le`, `gt`, `ne` and `ge` of every width with all 16 `abs` and `neg` sets on two VGPRs (wave32 and wave64; `v_cmpx_*` in wave32), and in wave32 with `abs` and `neg` on an SGPR source and on an integer or float inline constant or a literal on either source; a float constant reads as the f32 bits (their low half for 16-bit) or the f64 bits for 64-bit.
