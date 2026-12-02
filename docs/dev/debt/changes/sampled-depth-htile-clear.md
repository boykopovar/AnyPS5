# libSceAgcDriver

## add Functional

- [Single-sample depth sampled over an unbound HTILE fill](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver): a depth texture of format R32 float or R16 unorm whose metadata address is an HTILE range filled and not yet bound as a depth target reads its clear depth when every HTILE word proves the same clear of zero or one, and reads its texels as stored otherwise. The clear is proved only for a caller holding the GPU lock; an unlocked first lookup reads stored. Either clear word form is taken; stencil-in-HTILE state is not read. Only layer 0 at level 0 of the metadata is read, so a cube, a volume, a layered array, a view of a later layer, a multisampled texture and a multi-level view take the DCC key path as before. That the console's texture unit returns the clear depth for those tiles is inferred from the HTILE fast-clear rule, not measured.
