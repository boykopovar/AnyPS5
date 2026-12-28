# shader

## add Functional

- [GCN legacy and clamp float opcodes](../../../core/shader/recompiler/Translation/src/FloatInstructions.cpp) (shader, PS4) - `v_min/max_legacy_f32`, `v_rcp_clamp_f32`, `v_log_clamp_f32` and `v_rcp/rsq_legacy_f32` follow the [Sea Islands ISA](https://docs.amd.com/api/khub/documents/YO8RUh~LIQ5Cx3M_Kq9qkg/content) pseudo-code, not measured on a console or GCN GPU. Unconfirmed: min/max return the chosen operand's bits and take `v_min_f32`'s denormal mode; rcp/rsq_legacy give +0 for denormals and ±0; `v_log_clamp_f32` keeps +inf; NaN inputs and `omod` order. `v_log_legacy_f32`, `v_exp_legacy_f32`, `v_rcp_clamp_f64` and `v_rsq_clamp_f64` still throw.
  Labels: console, gpu, tested.
