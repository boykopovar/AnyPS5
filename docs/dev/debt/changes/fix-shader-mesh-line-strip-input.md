# shader

## add Functional

- [Line-strip mesh input](../../../core/shader/recompiler/Optimization/include/Optimization/ShaderStageInputInfo.hpp) (shader recompiler) - `VGT_PRIMITIVE_TYPE` 3 (line strip) sizes mesh entry as two vertices with a one-vertex step, matching AGC assembly, so a subgroup with one more vertex than primitives is accepted instead of throwing `mesh shader translation configuration is not supported`. Restartable strips use that step for the restart search window. Console line-strip adjacency and restart under GS are not measured.
