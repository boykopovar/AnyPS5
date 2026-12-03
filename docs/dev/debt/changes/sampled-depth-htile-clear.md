# libSceAgcDriver

## add Functional

- [Single-sample depth sampled with HTILE](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver): console sampling semantics are inferred from AMD's fast-clear format. Uniform zero and one are supported for R32 float and R16 unorm. The HTILE is identified by an unconsumed fill or a pipe-aligned GFX10 Z-swizzle descriptor for one 2D layer at mip 0. Descriptor-based proof also requires pending writes to settle. Copied HTILE words read the stored texels until a clear or fill covers the copy. The caller must hold the GPU lock and every metadata word must prove the same clear in one layout. Ambiguous words read the stored texels. The existing DCC path handles cube, volume, layered, non-base layer, multisampled and multi-level views; stencil-in-HTILE state is outside the proof.
