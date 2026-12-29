# libSceAgcDriver

## change [Descriptor pool recycling]

- [Descriptor pool recycling](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) frees sets individually only on lavapipe: [RADV 26.2.2](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.2.2/src/amd/vulkan/radv_descriptor_pool.c) initializes its free-set heap with 32 bytes beyond the backing allocation. An allocation-only RX 6600 test reproduces acceptance of a 4,128-byte set in a 4,096-byte pool; the reset-only path rejects it. Pools reset after their last set is released. A cached set can retain unused slots in an exhausted pool until eviction. A released set, a draw set evicted past `APS5_DESCRIPTOR_RECYCLE_SETS` included, waits for the next build with the same layout and image table size (`APS5_NO_RELEASED_SETS` turns this off), and a layout nothing asks for any more keeps its released sets while another set of their pool is cached. Peak gameplay pool memory remains unmeasured.
