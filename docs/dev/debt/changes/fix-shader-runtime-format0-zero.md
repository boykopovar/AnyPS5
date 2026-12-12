# shader

## add Functional

- [Buffer formats 78 to 127](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (shader recompiler) - the PS5's gfx1013 is not measured. On RDNA2 (gfx1036, AMD Windows driver 32.0.21045.5002, [hardware oracle](../HW_ORACLE.md) probes `buffer-load-format-xyzw-formats-8`, `buffer-load-dword-word3-fields`, `buffer-store-dwordx4-word3-fields` and `buffer-store-format-xyzw-word3-fields`), formatted and raw loads through a V# whose FORMAT is 78 or 127 left 0 in a destination that held 0, so a zero result and an unchanged destination are not told apart, and stores wrote nothing; `tbuffer_load_format_xyzw` loaded data through V# FORMAT 127. Here raw loads and stores through those formats access memory as through a valid format, a formatted access through a run-time V# records an `InvalidDescriptor` fault and stops the invocation, and one through a specialized V# throws `buffer specialization has an unsupported format`.
