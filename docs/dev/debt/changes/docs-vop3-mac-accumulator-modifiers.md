# shader

## add Functional

- [VOP3 accumulator modifiers of v_mac_f32 and v_mac_legacy_f32](../../../core/shader/recompiler/RdnaDecoder/src/RdnaVectorOpDecoder.cpp) (shader recompiler) - On gfx1010 (RX 5700 XT), both opcodes apply src2 absolute value then negation to the old destination. All 48 source modifier combinations with an accumulator modifier matched explicitly changing the accumulator sign on 729 input triples at each IEEE setting, with f32 denormals preserved, nearest-even rounding and DX10 clamp disabled. The PS5 gfx1013 is unmeasured.
