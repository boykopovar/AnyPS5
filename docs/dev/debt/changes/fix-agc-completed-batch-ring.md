# libSceAgcDriver

## change [Adaptive staging]

- [Adaptive staging](../../../core/libs/prx/libSceAgcDriver/Graphics/include/AdaptiveStaging.hpp) (libSceAgcDriver): whether a staged element pays for its two copies is decided by probing the frame GPU time, not from the element's accesses. The probe is measured on one title (PPSA03912, NVIDIA on Linux). It judges by the whole frame's GPU time, so a scene whose GPU load moves by itself can keep the slower mode until the next probe, 20 to 160 s later, and each probe runs a few frames in the slower mode. A frame with more than 2,048 batches gives the probe no time: the presenter settles a frame at the latest 2,048 batches after its first one (half of the 4,096 completion records the recorder keeps) and counts the batches the GPU has not finished by then as missing.
