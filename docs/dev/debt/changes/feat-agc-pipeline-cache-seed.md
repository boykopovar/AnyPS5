# libSceAgcDriver

## add Functional

- [Pipeline cache seeding](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - inherited Vulkan pipeline entries have no eviction or size bound. A new recompiler key can inherit every compatible entry from its newest predecessor. Closes when: inherited entries are bounded.
- [Pipeline cache seeding](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - the producer of a sibling cache file is not authenticated: a file another local user writes into the cache root is accepted when its format, checksum and Vulkan header match, and one whose headers match is read in full before its checksum is checked. After a refused sibling or none, the marker stops later attempts until it is removed. Closes when: sibling files are authenticated.
