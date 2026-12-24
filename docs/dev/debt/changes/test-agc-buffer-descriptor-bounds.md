# libSceAgcDriver

## add Functional

- [Guest buffer range](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - `addGuestBuffer` binds a V# over `stride * NUM_RECORDS` bytes (`NUM_RECORDS` at stride 0, whole dwords); an access past that reads 0 or is dropped. On gfx1036 (driver 32.0.21045.5002, [hardware oracle](../HW_ORACLE.md) probes `buffer-*-oob-*`, wave32) an access is in range for `OOB_SELECT` 0 if `index < NUM_RECORDS && offset < stride` (SOFFSET unchecked), 1 if `index < NUM_RECORDS`, 2 if `NUM_RECORDS != 0`, 3 unswizzled if `soffset <= NUM_RECORDS && offset + size <= NUM_RECORDS - soffset` (index unchecked); `size` is 4 per dword of a dword access, 16 for a `*_format_xyzw` 32_32_32_32 element. Those `OOB_SELECT` 0 rows do not straddle the record end: a later gfx1036 probe (driver 32.0.21044.64) of `buffer_load_dwordx2`, stride 6, swizzled and linear, returns 0 for the dword at offset 4, and the shader requires `offset + size <= stride`. The shader checks these rules, but the binding cuts 52 of 188 load rows and 12 of 40 store rows. [BufferDescriptorBounds](../../../core/libs/prx/libSceAgcDriver/tests/execution/BufferDescriptorBounds.cpp) pins the rest. gfx1013 is not measured. Closes when: they reach guest memory.
- [Unmeasured guest buffer ranges](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - the gfx1036 rows above do not cover swizzled addressing beyond a stride 8 `buffer_load_dword`, structured stores (the store rows are stride 0, index 0, offset 0, SOFFSET 0), a stride that is not a power of two, a structured V# with `NUM_RECORDS` 0, or a V# with a null base. Closes when: measured.

# shader

## add Functional

- [Swizzle bit at stride 0](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (shader recompiler) - a V# with word 1 bit 31 set and stride 0 is addressed linearly. On gfx1036 (Ryzen 9 9950X3D iGPU, driver 32.0.21045.5002, [hardware oracle](../HW_ORACLE.md), wave32) `buffer_load_dword` with `NUM_RECORDS` 64, `OOB_SELECT` 3, index 1 and offset 8 returns the dword at byte 68, the swizzled address with an index stride of 8, where the recompiler reads byte 8. This is one measured row, which does not give the range check of that case. Closes when: more rows are measured and the decode follows them.
