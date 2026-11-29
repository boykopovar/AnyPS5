# libSceAgcDriver

## add Functional

- [Biased raster depth](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (AGC driver) - with primitive depth clipping enabled, native fixed-function clamping of biased depth requires Vulkan depthClamp and VK_EXT_depth_clip_enable and matching guest and Vulkan clamp intervals in every viewport with a nonempty scissor. A different guest interval or a host lacking independent clipping keeps the previous biased-depth behaviour. Fragment depth exports remain separately handled.
