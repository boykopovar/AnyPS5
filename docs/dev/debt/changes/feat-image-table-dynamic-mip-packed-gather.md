# shader

## change [image table](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) T# faults (`unsupported operation`)

- Dynamic storage mip selection through an [image table](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) T# reserves consecutive descriptors for `BASE_LEVEL..LAST_LEVEL` (up to `StorageMipSlots`), drops out-of-range stores, and falls back to a switch without `shaderStorageImageArrayNonUniformIndexing`. 32/64-bit table atomics use `OpAtomic*` on `AtomicView`/`Atomic64View` (`Device` scope, relaxed, `AcquireRelease`/`UniformMemory`); the host needs `VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT`. Packed loads, stores, horizontal gathers (`image_gather4h_pck`, 2D `image_gather8h_pck`), BY2/BY4 loads, and measured PCK2/PCK4 loads reuse direct-path rules; null entries read zero/drop stores and unsupported entries fault only in active lanes. Cube entries and non-2D `image_gather8h_pck` tables stay rejected.

## change PS5 gfx1013 packed and BY [image-table behavior]

- PS5 gfx1013 packed and BY [image-table behavior](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) is unmeasured. Runtime selection reuses the existing direct-path numerics and gfx1035 BY2/BY4 and PCK2/PCK4 load restrictions, not a new console measurement. Dynamic storage mip selection through tables uses the entry's `BASE_LEVEL` through `LAST_LEVEL` range; BY2/BY4 stores remain rejected through a table, and PCK2/PCK4 stores through a table are rejected before GPU submission. Formats whose bits cannot be recovered or reproduced through the selected view remain rejected.
