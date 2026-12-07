# shader

## add Functional

- [Reserved buffer DST_SEL values](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (shader recompiler) - the PS5's gfx1013 is not measured. On RDNA2 (gfx1036, AMD Windows driver 32.0.21045.5002, [hardware oracle](../HW_ORACLE.md) probe `buffer-load-format-xyzw-dst-sel`), `buffer_load_format_xyzw` with DST_SEL 2 returned the format's channel at the selector's own position on 8_8_8_8 UNORM and UINT and 32_32_32_32 FLOAT, as here, and DST_SEL 3 left 0 in a destination that held 0, so a zero and an unchanged destination are not told apart. A formatted load through DST_SEL 3, through DST_SEL 2 at a position the format has no channel for, or through DST_SEL 2 in a GCN shader throws `buffer specialization has a reserved component selector` or `reserved prepared vertex component selector` when the V# is specialized or a vertex input, and records an `InvalidDescriptor` fault and stops the invocation when the V# is read at run time.
