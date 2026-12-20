# libSceAgcDriver

## add Functional

- [Storage cache admission](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) charges the budget of the device being admitted with that device's live storage images on the device-local heap the budget reads (`StorageTexture::LiveBudgetBytes(device, heap)`), including depth-plane images that never entered the storage cache, and caps that device's cached storage images on every heap at the larger of the budget and its ceiling. A device without a device-local heap is still charged with the live storage images of every Vulkan device in the process. Labels: gpu
