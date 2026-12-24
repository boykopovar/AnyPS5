# shader

## change A [pass-through input]

- A [pass-through input](../../../core/shader/recompiler/Optimization/src/HostInterpolationChecker.cpp) (flat shading, offset bit 5) that a pixel shader reads only with 32-bit `v_interp_mov_f32` P0: which vertex the console passes as P0 is unmeasured. With `PROVOKING_VTX_LAST`, rect lists, points, lines, mesh and tessellation draws with such an input throw, as do triangle strips, whose odd triangles have a device-dependent vertex order, unless the vertex shader writes a layer. Where the shader would otherwise use the generated barycentric stages (not on RADV, which falls back to native per-vertex inputs), the input is a `Flat` one and the host's first provoking vertex gives it. In last mode that would be the last vertex, so vertex-path triangles recompile the pixel shader with emulated barycentrics and take P0 from the generated stages; the cost of that extra stage is not measured.
