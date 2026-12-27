# libSceAgcDriver

## add Opt-in draw paths

- [Kept bindless DCC entries](../../../core/libs/prx/libSceAgcDriver/Graphics/src/BindlessResolvers.cpp) (`APS5_BINDLESS_IMAGES=1`) - a serve keeps a DCC entry without a lookup, relying on every GPU write of the surface or its keys being noted until its bytes land and on the write watch for CPU stores. Any change of the pending results, depth surfaces or multisample claims, wherever in memory, sends every kept entry through one lookup. Always looked up: entries under a pending write or in memory the watch does not cover, with a depth or multisampled surface over the image or its keys, viewing a storage image of another range, or whose metadata may be HTILE (R32_SFLOAT, R16_UNORM, integer formats in a depth layout). A kept entry does not count as a use in the texture cache: over its ceiling the texture can be evicted before an idle one and uploaded again. Closes when: the serials are kept per address range and a kept entry counts as a use.
