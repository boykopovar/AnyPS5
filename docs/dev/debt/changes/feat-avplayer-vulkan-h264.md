# libSceAvPlayer

## add Functional
- [AvPlayer Vulkan H.264 playback](../../../core/libs/prx/libSceAvPlayer/src/Source.cpp) is experimental and requires an explicit MinGW build option, a Vulkan-enabled FFmpeg package and an enabled H.264 decode queue. Frames still pass through a synchronous host readback into the existing guest NV12 buffer. GPU-resident playback, other hardware codecs and driver equivalence outside the tested Windows RX 7800 XT remain unverified. Labels: gpu, windows, tested
