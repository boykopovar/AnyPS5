# shader

## change [f32 NaN payload elimination]

- [f32 NaN payload elimination](../../../core/shader/recompiler/Optimization/src/NanPayloadEliminator.cpp) (shader recompiler) - a NaN-result select is replaced by its non-NaN arm when no sink observes the payload, which relies on the host returning a NaN for a NaN input to GLSL.std.450 `Floor`, `Ceil`, `Trunc`, `RoundEven`, `Fract`, `Sqrt` and `Exp2` under `SignedZeroInfNanPreserve`. Verified through the f32 execution tests on NVIDIA (RTX 4060, driver 621.14) and through `agc_driver_f32_function_nan_payloads` on AMD (RX 5700 XT and Ryzen 7000 integrated graphics, driver 26.11.2, Windows), NVIDIA (GTX 1660 Ti, driver 620.73.04, Linux) and llvmpipe (LLVM 22.1.2). Intel is not measured. The NaN tests of `v_exp_f32` are kept even when nothing observes the payload, so its results do not check the assumption for `Exp2`.
