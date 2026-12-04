# libSceAgcDriver

## add Functional

- [Single-sample depth sampled over an unbound HTILE fill](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver): an R32 float or R16 unorm depth texture whose metadata is an HTILE fill not yet bound as a depth target reads its clear depth when every HTILE word proves one clear of zero or one, and its stored texels otherwise. Only a caller holding the GPU lock proves a clear. A fill proves nothing until its dispatch is recorded; a dispatch dropped before that (a pending compile, a refused dispatch that is skipped, a skipped pipeline, an error) takes its record back. Stencil-in-HTILE state is not read. Only layer 0 at level 0 is read, so a cube, a volume, a layered array, a later-layer view, a multisampled and a multi-level texture take the DCC key path. That the texture unit returns the clear depth is inferred from the HTILE fast-clear rule, not measured.
