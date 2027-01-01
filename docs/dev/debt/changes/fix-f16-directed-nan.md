# shader

## add Functional

- [Scalar f16 NaN results in a directed f16 round mode](../../../core/shader/recompiler/Translation/src/FloatInstructions.cpp) (`v_add/sub/subrev/mul/fma/fmac/fmamk/fmaak_f16` with `FLOAT_MODE` f16 rounding 1 to 3) - the PS5's gfx1013 is not measured. A NaN result is selected as at nearest even: the first NaN of the sources after `neg`/`abs` and the subtraction's sign, with the fma addend skipped when the product is infinity times zero, quieted only with IEEE_MODE=1, else 0xfe00. Measured on RDNA1 (gfx1010, RX 5700 XT, AMD Windows driver 32.0.21045.29003, hardware oracle) over 1,024 rows at IEEE 0 and 1, f16 denormal modes 0 to 3, every f16 round mode and FP16_OVFL 0 and 1, and pinned for 12 rows in `agc_driver_f16_directed_nan_propagation`.
