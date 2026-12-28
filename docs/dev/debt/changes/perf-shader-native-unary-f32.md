# shader

## add [Native special values of the f32 unary functions]

- [Native special values of the f32 unary functions](../../../core/shader/recompiler/Translation/src/FloatInstructions.cpp) (shader recompiler) - `v_rcp_f32`, `v_rsq_f32`, `v_sqrt_f32`, `v_exp_f32` and `v_log_f32` return the device's own special values and NaN results where the startup probe `ProbeNativeUnaryF32` finds them equal to the selected ones. The probe measures compute shaders with f32 denormals flushed; the graphics stages rely on the same device behaviour, and shaders that keep f32 denormals keep the selections. Where a driver merges `v_rcp_f32` with the `v_sqrt_f32` it reads (AMD on RDNA4), `v_sqrt_f32` stays selected as a whole, although alone it is right. The probe knows only the merges its nineteen chains hold. The series near 0 (`v_exp_f32`) and near 1 (`v_log_f32`) are still evaluated on every device.
