# libSceAgcDriver

## add Functional

- [PS4 (GCN) geometry render target index](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderValidation.cpp) (libSceAgcDriver, PS4) - not measured on a console. With `PA_CL_VS_OUT_CNTL` USE_VTX_RENDER_TARGET_INDX and the misc vector enabled, the copy VS's render target index becomes the geometry stage's `gl_Layer`, written before each emitted vertex, when the device has `VK_EXT_shader_viewport_index_layer`. A primitive whose vertices carry different indices takes the layer of the vertex Vulkan selects; which vertex GCN takes is not measured. The copy VS's viewport index (`USE_VTX_VIEWPORT_INDX`) still throws as an unsupported geometry built-in.
