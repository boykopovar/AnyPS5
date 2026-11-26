# libSceAgcDriver

## change [Barycentrics without mesh shaders]

- [Barycentrics without mesh shaders](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/Draw.cpp) (AGC driver) - console interpolation equivalence is not measured. On a device without `VK_EXT_mesh_shader` and `VK_KHR_fragment_shader_barycentric`, a mesh-path pixel shader that emulates barycentrics is compiled as on the vertex path and the [readback vertex shader](../../../core/shader/recompiler/SpirvBackend/src/MeshReadbackVertexShader.cpp) writes its inputs: each corner is its own vertex, so it writes its slot's one-hot weights (times `1/w` for offset barycentrics), all three corners' per-vertex values and the provoking corner's flat values (from the mesh record layout), so `VK_EXT_provoking_vertex` is not needed. Line output and a flat per-vertex input with the last provoking vertex throw.

## add Functional

- [Mesh compute readback cache](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp) (libSceAgcDriver) - `MeshComputeStages` keeps built readback vertex shaders in a static map keyed by mesh variant id, and by the pixel shader's SPIR-V hash when it emulates barycentrics, with no trim or eviction. Fine for a fallback path with few distinct mesh programs; a title cycling many mesh variants would grow it without bound. Follow-up: bound it (LRU or cap with `Require`) and add a metric.
- [Mesh compute multi-record indirect](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp) (libSceAgcDriver) - a mesh-path indirect draw with more than one CPU-read record that runs through the compute fallback throws: `recordMeshArguments` resolves only one record into one argument buffer and `recordMeshCompute` makes one output and one dispatch. Follow-up: resolve each record into its own arguments and output, or dispatch once per record.

# shader

## add Functional

- [Mesh-path points run as compute](../../../core/shader/recompiler/Recompiler.cpp) (shader recompiler) - a mesh-path draw with point output (`outputPrimitiveSize` 1) that runs through the compute fallback (a device without `VK_EXT_mesh_shader`) throws: the vertex record carries no point size and the readback draws triangle or line lists only. The native mesh stage draws such points natively.
