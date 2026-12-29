# libSceAgcDriver

## add Functional

- [Sampled cache budget reclaim](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) skips sampled-pressure reclaim when MoltenVK defers Vulkan destruction to a queue-idle drain. Closes when: idle pooled allocations can be released and re-queried synchronously on MoltenVK without waiting for unrelated work on the queue. Labels: macos, gpu
- [Host-backed sampled admission](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) uses its heap-report target as an eviction target, not a ceiling: the texture exists before admission and is admitted after the candidates run out, as with the cache budget. The exclusion of reclaimed bytes from that target is estimated from successive VK_EXT_memory_budget reports, which do not say whether a release is already reflected, so a lagging report can pass reclaimed bytes to host-backed admission or keep charging bytes live allocations took. Labels: gpu
