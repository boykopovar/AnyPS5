# shader

## add Functional

- [Directed f16 rounding of v_add/sub/subrev/mul/fma/fmac/fmamk/fmaak_f16](../../../core/shader/recompiler/Translation/src/FloatInstructions.cpp) is not measured on the PS5's gfx1013. These follow `FLOAT_MODE` bits 3:2, also when `s_round_mode` sets them, with the rounding and result flush of `v_pk_add/mul/fma_f16`; with IEEE=0 a signaling NaN input is still returned quieted, as at nearest-even with f16 denormals flushed. Measured on gfx1010 (RX 5700 XT, AMD Windows driver 32.0.21045.29003) with [tools/hw-oracle](../HW_ORACLE.md) over 1,024 operand triples and 14 forms (clamp, omod, neg and abs included) in all 64 IEEE, f16 denormal, f16 round and FP16_OVFL modes. Pinned by [ScalarF16DirectedRounding.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/ScalarF16DirectedRounding.cpp).
