# libSceAgcDriver

## change dynamic mip-level pairing is unimplemented

- An [image-table T#/S# pair](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) whose texture exposes multiple mip levels after the MAX_MIP clamp can keep its direct anisotropic ANISO_OVERRIDE sampler in the per-draw table path, provided no direct use of that sampler needs the single-level variant. Table S#s and per-draw table textures that need a single-level or mixed-level sampler variant still refuse on selection. Bindless image heap coverage remains separate. Closes when: table sampling can choose an ANISO_OVERRIDE sampler variant according to the selected texture's mip range.
