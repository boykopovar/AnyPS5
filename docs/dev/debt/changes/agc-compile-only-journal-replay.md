# libSceAgcDriver

## add Functional

- [Compile-only pipeline journal replay](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (libSceAgcDriver) - A compile-only device skips graphics recipes and compute specialization constants that carry the live device's atomic lock table address. Closes when: compile-only replay reproduces those recipes with the live device's layout and specialization.
- [Compile-only pipeline cache probe](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (libSceAgcDriver) - Read-only probes enable Vulkan pipeline creation cache control when available. They report the driver's result, which has not been compared with compilation at first use by a device without the feature enabled. Closes when: driver probe results have been checked against matching first-use pipeline builds.
