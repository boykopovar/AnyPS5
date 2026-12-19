# libSceAgcDriver

## add Functional

- An [image table](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) entry whose sampler clamps to a transparent-black border of the other numeric class than its image (an integer border on a float image or the reverse) samples through the one host sampler built with the S#'s class. Both transparent-black borders are all zero, but Vulkan defines the integer and float border colors separately, so a zero border read through the other class is the host driver's behaviour and was only checked on an AMD Radeon RX 9070. Opaque borders of the other class throw.
