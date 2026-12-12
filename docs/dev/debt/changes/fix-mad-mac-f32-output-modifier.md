# shader

## add Functional

- [The v_mad_f32 and v_mac_f32 output modifier](../../../core/shader/recompiler/Translation/src/FloatInstructions.cpp) (`mul:2`, `mul:4`, `div:2`; gfx10.1 only) is applied whenever IEEE mode is off, in all four f32 denormal modes, with the bit-level result of the f32 path and clamp after it, and ignored with IEEE mode on. Measured on gfx1010 (RX 5700 XT, AMD Windows driver 32.0.21045.29003) with [tools/hw-oracle](../HW_ORACLE.md) over 1,036 operand triples for `v_mad_f32` and `v_mac_f32_e64`, with and without clamp, in all 32 IEEE, f32 denormal and f32 round modes; in the directed round modes `mul:2` and `mul:4` overflow as the round mode says, as on the f32 path. The PS5's gfx1013 is not measured. Pinned by [F32OutputModifier.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/F32OutputModifier.cpp).
