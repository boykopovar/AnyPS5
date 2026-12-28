# libSceAgcDriver

## add Functional

- [Memory policy device classes](../../../core/libs/prx/libSceAgcDriver/Graphics/include/MemoryPolicy.hpp) (libSceAgcDriver) - `DiscreteResizableBar` is detected from the heaps (a host-visible device-local memory type on the largest device-local heap) but no decision uses it yet; it is not checked against a ReBAR setting on real hardware. Two decisions follow the driver rather than the class: NVIDIA's proprietary driver copies draw inputs and takes read traps over host-pointer imports on any OS, and AMD's Windows driver copies them on a discrete GPU and takes read traps on any GPU. The staging pool's system-memory heap check stays in `BufferPool::DeviceBudget`, because it runs on the budget-capped heaps.

## change [Written staging window on discrete GPUs]

- [Written staging window on discrete GPUs](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - a written buffer element of a dispatch that is not swept is staged device-local up to 8 MiB on a discrete GPU and up to 2 MiB otherwise (`MemoryPolicy::writtenShadowMax`); `APS5_WRITTEN_SHADOW_MAX_KIB` replaces either bound. The 8 MiB figure comes from one title on one NVIDIA Windows system (PPSA09911: a 2.5 and a 3.3 MiB skin-cache output written in place cost 55 ms of GPU time per frame, 1.8 ms of extra staging copies once staged); the point where the two copies of a larger element cost more than its in-place stores, and whether AMD or Linux drivers move it, has not been measured. The window is per element and per use, so a kernel that streams once through an element inside the window pays the copy-in and the copy-back on every dispatch.
