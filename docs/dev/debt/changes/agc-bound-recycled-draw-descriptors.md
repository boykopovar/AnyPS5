# libSceAgcDriver

## change [Descriptor pool recycling]

- [Descriptor pool recycling](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) frees sets individually only on lavapipe: [RADV 26.2.2](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.2.2/src/amd/vulkan/radv_descriptor_pool.c) initializes its free-set heap with 32 bytes beyond the backing allocation. An allocation-only RX 6600 test reproduces acceptance of a 4,128-byte set in a 4,096-byte pool; the reset-only path rejects it. Pools reset after their last set is released. A cached set can retain unused slots in an exhausted pool until eviction. A retired draw set evicted past `APS5_DESCRIPTOR_RECYCLE_SETS` keeps its slots until its pool's last set is released, so a draw working set above that limit allocates new slots and can open more pools than a per-layout list would; peak gameplay pool memory remains unmeasured.
