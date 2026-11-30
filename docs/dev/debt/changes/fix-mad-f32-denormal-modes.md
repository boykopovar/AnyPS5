# shader

## change [v_mad_f32, v_mac_f32, v_madak_f32 and v_madmk_f32]

- [v_mad_f32, v_mac_f32, v_madak_f32 and v_madmk_f32](../../../core/shader/recompiler/Translation/src/FloatInstructions.cpp) (gfx10.1 only) leave f32 denormals and NaN bits to the driver in f32 denormal modes 0 and 3, unlike the console, while modes 1 and 2 flush sources, tiny products and results to zero and resolve NaNs with invalid-product priority (modes 0 and 3 wait for #981 after #5782 measured 15× main on a `v_mac_f32` chain on RX 5700 XT, 23× on RTX 3070 and 6× branched). Measured on gfx1010 (RX 5700 XT, AMD Windows driver 32.0.21045.29003 through HIP, 2,120 triples on `v_mad_f32`/`v_mac_f32` and 1,540 literal pairs on `v_madmk_f32`/`v_madak_f32` across all 32 IEEE, denorm32 and round32 modes; gfx1013 unmeasured): product rounds separately; sources, tiny products after 24-bit unbounded rounding and results flush in modes 0 to 3; round mode 2 gives -0 on opposite-sign zero sums.
