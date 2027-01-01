# libSceAgcDriver

## change [Repacked format-43 copies]

- [Repacked format-43 copies](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver): a sampled texture of format 43 (10-bit R, 11-bit G and B unsigned floats from bit 0) is uploaded into a `B10G11R11_UFLOAT` image with its R and B fields swapped (`RepackTextureWord`) and viewed with R and B swapped back. A texture whose results a storage image still holds is copied from it again, whole, whenever the image changed (`RefreshDepthCopy`); a 3D one is flushed to guest memory and uploaded instead. Storage reads and writes of format 43 keep the packed `R32_UINT` path. Multisampled textures of the format use the packed `R32_UINT` words too and are decoded in the shader; `image_sample` of them throws. A W select reads X there, as RDNA2 repeats channels for format 36 (measured on an RX 6650 XT, not on the console), while the repacked single-sample view reads 1.
