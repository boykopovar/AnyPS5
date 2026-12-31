# shader

## add Functional

- [SDWA selections on VOP1](../../../core/shader/recompiler/RdnaDecoder/src/RdnaVectorOpDecoder.cpp) (shader recompiler) - byte and word selects on `v_movrels_b32`, `v_movreld_b32`, `v_movrelsd_b32` and `v_movrelsd_2_b32` throw, as do `neg` and `abs` on a byte or word source of `v_mov_b32`: neither is measured. Every other VOP1 opcode with an SDWA form takes every `SRC0_SEL` with every `DST_SEL` and `DST_U`: the source is selected, zero- or sign-extended, `neg` and `abs` change its sign bit (15 for a 16-bit operand, else 31), and the plain result is placed. That rule is measured on RDNA2 for the opcodes in the other SDWA entries; byte and word sources of the f32 opcodes and byte sources of the f16 conversions and frexps follow it unmeasured, as does the PS5's gfx1013. [SdwaVop1Selections](../../../core/libs/prx/libSceAgcDriver/tests/execution/SdwaVop1Selections.cpp) checks every opcode against its plain form. Labels: console, gpu, tested.
