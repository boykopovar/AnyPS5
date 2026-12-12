# shader

## add Functional

- [v_exp_f32, v_log_f32, v_sin_f32 and v_cos_f32 with `APS5_EXACT_RCP`](../../../core/shader/recompiler/SpirvBackend/src/SpirvAlu/SpirvAluEmitterTranscendental.cpp) - the PS5's gfx1013 is not measured; without the switch they keep the driver results described above. With it each runs AMD rocjitsu's integer model of the unit, fitted to RDNA 3 and 4 captures (MIT, notice in the file), which also matches RDNA2 gfx1036 on every input checked. Inputs are still flushed per the denormal mode, and zeros, infinities and NaNs are still chosen on the bits; all four f32 denormal modes were measured. The f16 forms round the f32 result: that is the hardware's `v_log_f16`, `v_sin_f16` and `v_cos_f16` on every normal input, and `v_exp_f16` on all but 0x11c5, an f32 tie the hardware rounds up. Each instruction calls a function the shader defines once.
