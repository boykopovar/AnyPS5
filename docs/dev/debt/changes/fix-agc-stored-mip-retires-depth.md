# libSceAgcDriver

## add Functional

- [Depth surfaces under a stored mip](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) are retired when a level bound for storage writes covers them. Only single-sample D32 planes in the 64 KiB Z_X layout are written back to guest memory first, so the contents of any other depth surface there, such as D16, are lost even where the shader does not write.
