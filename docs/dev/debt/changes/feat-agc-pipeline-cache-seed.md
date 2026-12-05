# libSceAgcDriver

## add Functional

- [Pipeline cache seeding](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - inherited Vulkan pipeline entries have no eviction or size bound. A new recompiler key can inherit every compatible entry from its newest predecessor. Cache writers in separate processes can still race when updating the same destination file. Closes when: inherited entries are bounded and writers in separate processes serialize updates.
