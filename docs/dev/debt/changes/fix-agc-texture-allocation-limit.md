# libSceAgcDriver

## change [AGC buffer allocations]

- [AGC buffer allocations](../../../core/libs/prx/libSceAgcDriver/Graphics/src/BufferPool.cpp) retry memory refusals after reclaiming idle buffers and unused slab blocks. When the live allocations reach the device's `maxMemoryAllocationCount`, the pool releases its oldest idle allocation, then cached images last used before the previous present. The limit can still be exceeded, which is invalid Vulkan use: when a release does not bring the count under it because the images are in use or recent, wait for destruction or are behind a held lock, the driver is asked for one more and the count can stay above the limit until the caches shrink, and memory allocated outside the pool is counted but releases nothing. A driver that refuses it fails the allocation. Live resources have no global byte bound. Some device buffers and images can use host memory as described under "Host placement after a device-memory refusal".
