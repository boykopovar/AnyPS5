# libSceAgcDriver

## add Functional

- [Hardware stereo second eye](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/Draw.cpp) (libSceAgcDriver) - that the misc vector's W is the second eye's clip X (`PA_CL_VS_OUT_CNTL` bit 24) and `PA_STEREO_CNTL` bits 19-22 its viewport offset is recovered from PPSA05666, which sets 0x04080000; bit 26 is not decoded. Only triangles from the plain vertex path reach the second eye; tessellation, mesh and rect-list draws, pixel shaders with emulated barycentrics, vertex shaders that write `gl_Layer` or cull distances or export too much for the geometry limits, draws whose depth is remapped for want of `VK_EXT_depth_range_unrestricted`, and devices without `geometryShader` or `multiViewport`, draw the first eye alone
