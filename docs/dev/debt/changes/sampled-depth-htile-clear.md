# libSceAgcDriver

## add Functional

- [Single-sample depth sampled over an unbound HTILE fill](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver): a depth texture of format R32 float or R16 unorm whose metadata address is an HTILE range filled and not yet bound as a depth target reads its clear depth when every HTILE word proves the same clear of zero or one, and reads its texels as stored otherwise, including when only some tiles are cleared. Either accepted clear word form is taken; stencil-in-HTILE state, arrays and mips of the metadata are not read. That the console's texture unit returns the clear depth for those tiles is inferred from the HTILE fast-clear rule, not measured.
