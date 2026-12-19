# shader

## change [64-bit LDS atomics]

- [64-bit LDS atomics](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvMemoryInstructions.cpp) (`ds_*_u64`, `ds_*_b64`, `ds_*_f64`) still lack hardware verification against plain `ds_read_*`, `ds_write_*`, sub-dword writes, `ds_append_u32`/`ds_consume_u32`, `ds_condxchg32_rtn_b64`, and flat atomics on PS5 gfx1013. On compute shaders, devices with `VK_KHR_workgroup_memory_explicit_layout` and `shaderSharedInt64Atomics` alias `u32` and `u64` `Block` structs (all workgroup variables decorated `Aliased`) so 64-bit and 32-bit LDS atomics run natively without the lock word; devices without either feature still take the workgroup spinlock on both widths (throughput unmeasured). Unaligned 64-bit atomics record the `Unaligned` BDA fault and return 0 without stopping the wave. Device-memory LDS with `shaderBufferInt64Atomics` still uses a lock-free 64-bit storage-buffer view.
