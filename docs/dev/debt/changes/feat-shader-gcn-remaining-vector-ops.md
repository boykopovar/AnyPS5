# shader

## add Functional

- [GCN `v_log/exp_legacy_f32`, `v_rcp/rsq_clamp_f64` and `v_cvt_pkaccum_u8_f32`](../../../core/shader/recompiler/RdnaDecoder/src/GcnOpcodeTables.hpp) (shader, PS4) - follow the [Sea Islands ISA](https://docs.amd.com/api/khub/documents/YO8RUh~LIQ5Cx3M_Kq9qkg/content) descriptions, not measured on a console or GCN GPU. `v_log/exp_legacy_f32` run as `v_log/exp_f32`; the ISA gives them the precision of older GPUs, which is not reproduced. The f64 clamps start from the PS5 `v_rcp/rsq_f64` results. Unconfirmed: `v_rsq_clamp_f64` of -0 gives -max double, the f64 clamp comes before `omod`, NaN inputs, and `v_cvt_pkaccum_u8_f32` rounds and saturates like `v_cvt_pk_u8_f32`.
  Labels: console, gpu, tested.
