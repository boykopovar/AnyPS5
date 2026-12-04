# libSceAgcDriver

## add Functional

- [Sampled cache budget reclaim](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) skips sampled-pressure reclaim when MoltenVK defers Vulkan destruction to a queue-idle drain. Closes when: idle pooled allocations can be released and re-queried synchronously on MoltenVK without waiting for unrelated work on the queue. Labels: macos, gpu
