# libSceAgcDriver

## add Functional

- [Pipeline cache seeding](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - inherited Vulkan pipeline entries have no eviction or size bound. A new recompiler key can inherit every compatible entry from its newest predecessor. Cache writers in separate processes hold no common lock. A save checks the destination's header again just before replacing it and leaves a file another writer replaced during the save to its next merge, but a replacement between that check and the rename is still overwritten. Closes when: inherited entries are bounded and writers in separate processes serialize updates.
