# libSceAgcDriver

## add Functional

- [Label read traps over a new import](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver, Windows): NVIDIA's driver (RTX 5080, 621.24) loses the device when a page of a host pointer import is `PAGE_NOACCESS` at the import's first submission; after a first completed submission it does not. A label therefore submits and waits for the deferred read of an import under an image before it traps that image's reads, under the GPU mutex and once per import; if that read fails, the label stores the image instead. The cost of that wait is not measured in a title. With `APS5_NO_DEFERRED_SETTLES=1`, or on a device with no settle queue, no such read exists and the trap can still come first.
