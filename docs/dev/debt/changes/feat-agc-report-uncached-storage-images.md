# libSceAgcDriver

## add Functional

- [Storage cache admission](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) charges the budget of the device being admitted with the live storage images of every Vulkan device in the process (`StorageTexture::LiveBudgetBytes`), including depth-plane images that never entered the storage cache. With two devices holding storage images at once, one device's images shrink the other's storage budget. Labels: gpu
