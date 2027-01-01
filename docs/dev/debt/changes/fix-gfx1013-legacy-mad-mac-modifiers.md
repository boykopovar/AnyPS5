# shader

## add Functional

- The [VOP3 result modifiers](../../../core/shader/recompiler/Translation/src/FloatInstructions.cpp) (`mul:2`, `mul:4`, `div:2`, `clamp`) on `v_mad_legacy_f32` and `v_mac_legacy_f32_e64` follow the f32 scale and clamp rules in the [AMD RDNA 1.0 ISA, section 6.3](https://www.amd.com/content/dam/amd/en/documents/radeon-tech-docs/instruction-set-architectures/rdna-shader-instruction-set-architecture.pdf). Measured natively on RDNA1 (`gfx1010`, RX 5700 XT, driver 32.0.21045.29003, 838,656 `round32`/`ieee`/`dx10_clamp`/`denorm32` results, `neg`/`abs`, and `s_denorm_mode` 0..3): only `IEEE_MODE` gates `omod` (`denorm32` 0..3 and `s_denorm_mode` 0..3 all scale when `IEEE_MODE=0`), `[2^-126, 2^-125)` `div:2` returns signed zero in all 4 round modes, overflow follows `round32`, and `clamp` runs last (`-0` to `+0`, NaN to `0` if `DX10_CLAMP`). Native gfx1013 remains unmeasured. Closes when: compared with native gfx1013.
