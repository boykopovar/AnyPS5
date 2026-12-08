# libSceAgcDriver

## add Functional

- [Pipeline cache seeding](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - inherited Vulkan pipeline entries have no eviction or size bound. A new recompiler key can inherit every compatible entry from its newest predecessor. Closes when: inherited entries are bounded.
