# shader

## add Functional

- [32-bit LDS atomics against a 64-bit one](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvMemoryInstructions.cpp) - on gfx1151 the LDS serialises `ds_add_u64` on a slot with each of `ds_sub/inc/dec/min/max` (signed and unsigned), `ds_and/or/xor`, `ds_mskor`, `ds_wrxchg_rtn`, `ds_cmpst_rtn` (`_b32` and `_f32`), `ds_add/min/max_f32` and a 32-bit `flat_atomic_add` through the LDS aperture, on either dword: 512 lanes of each in one wave32 workgroup lose no update in 64 runs. This covers what the 64-bit LDS atomics entry calls extrapolated from `ds_add_u32`. [The execution test](../../../core/libs/prx/libSceAgcDriver/tests/execution/LdsMixedWidthOperations.cpp) holds the recompiler's workgroup lock to the same results. The other 32-bit flat atomics, 64-bit operations other than `ds_add_u64`, wave64 and the returned values of operations other than exchange and compare were not measured. Closes when: measured on a PS5
