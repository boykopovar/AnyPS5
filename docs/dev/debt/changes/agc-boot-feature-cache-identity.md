# libSceAgcDriver

## add Functional

- [Boot feature manifest timing](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (libSceAgcDriver) - the manifest is printed once the first device has created its pipeline cache, so a device that fails before then prints none, and `shader_cache_source_version` is `none` when the shader cache is disabled. Closes when: the manifest is printed before device creation without computing the cache version early.
