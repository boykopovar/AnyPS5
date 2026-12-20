# libSceAgcDriver

## add Functional

- [Storage cache admission](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) charges the budget of the device being admitted with that device's live storage images on the device-local heap the budget reads (`StorageTexture::LiveBudgetBytes(device, heap)`), including depth-plane images that never entered the storage cache. A device without a device-local heap is still charged with the live storage images of every Vulkan device in the process. The cache's own byte count spans every device and heap, so while the live images on the budgeted heap are fewer than the cached bytes, images cached on a host heap or for another device still count against the budget. Labels: gpu
