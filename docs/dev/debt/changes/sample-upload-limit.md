# libSceAgcDriver

## change [Sampled and storage views of 1 GiB or more]

- [Sampled and storage views of 1 GiB or more](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) that stay whole are only logged (sampled views by `cachedTexture`, storage views by `cachedStorageTexture`), with the registered guest range holding their base and how many of their slices fit in it; nothing is capped to that range. PPSA26344 samples a 1467 MiB cube array window of which only 838 of 2934 slices lie inside its 3380 MiB range: the rest is read from whatever follows the range. Whether such slices are ever sampled is not measured. A sampled snapshot larger than Vulkan's `maxMemoryAllocationSize` is read straight into its upload buffer, which is allocated first, so a failed allocation costs no host memory; a smaller one can still exhaust host memory. Closes when: sampled uploads can stream in bounded pieces without losing layers or overlooking a guest write.
