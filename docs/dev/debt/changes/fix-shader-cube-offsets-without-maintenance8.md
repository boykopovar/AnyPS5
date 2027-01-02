# shader

## add Functional

- [Computed texel offsets without VK_KHR_maintenance8](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) (shader recompiler) - on a device without `VK_KHR_maintenance8` and `shaderImageGatherExtended`, an image sampled (`image_sample*_o`) with a texel offset that is not a constant keeps its cube modes, where the offset is dropped as on RDNA2 (see Cube texel offsets), besides the modes an unnormalized S# can sample. When its S# cannot fold offsets into the coordinates (it is also used by a gather, or by an access with an implicit LOD or gradients whose S# cannot sample its base level when unnormalized), only the cube modes are kept and any other T# is refused when the image mode is selected (`takes only cube images`). A normalized S# is accepted only when every image it samples takes a cube mode.
