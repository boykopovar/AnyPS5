# libSceAgcDriver

## add Functional

- [Compile-only pipeline journal replay](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (libSceAgcDriver) - A compile-only device skips graphics recipes and compute specialization constants that carry the live device's atomic lock table address. It creates no bindless descriptor heap, so a compute recipe whose module uses the heap is counted as rejected and its pipeline is built at first use. Closes when: compile-only replay reproduces those recipes with the live device's layout, specialization and descriptor heap.
- [Compile-only pipeline cache probe](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (libSceAgcDriver) - Read-only probes enable Vulkan pipeline creation cache control when available. They report the driver's result, which has not been compared with compilation at first use by a device without the feature enabled. Closes when: driver probe results have been checked against matching first-use pipeline builds.
