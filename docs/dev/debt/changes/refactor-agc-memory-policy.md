# libSceAgcDriver

## add Functional

- [Memory policy device classes](../../../core/libs/prx/libSceAgcDriver/Graphics/include/MemoryPolicy.hpp) (libSceAgcDriver) - `DiscreteResizableBar` is detected from the heaps (a host-visible device-local memory type on the largest device-local heap) but no decision uses it yet; it is not checked against a ReBAR setting on real hardware. Two decisions follow the driver rather than the class: NVIDIA's proprietary driver copies draw inputs and takes read traps over host-pointer imports on any OS, and AMD's Windows driver copies them on a discrete GPU. The staging pool's system-memory heap check stays in `BufferPool::DeviceBudget`, because it runs on the budget-capped heaps.
