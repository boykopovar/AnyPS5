# libSceAgcDriver

## add Functional

- [ARRAY_PITCH in texture descriptors](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestTextureResource.cpp) - on a 3D T#, `ARRAY_PITCH` 1 (UAV mode) is accepted only at `BASE_LEVEL` 0 and `BASE_ARRAY` 0, where it addresses the same slices as `ARRAY_PITCH` 0 (SRV mode). A UAV-mode 3D T# at a later level throws, because its `DEPTH` then counts that level's slices and the level-0 depth cannot be recovered from it, and other values throw too. Non-3D T#s ignore the field. The rule is Mesa's (`src/amd/common/ac_descriptors.c`, `ac_build_gfx10_texture_descriptor`; `src/amd/vulkan/radv_image_view.c`), not a console measurement. A PS4 (GCN) T# with a nonzero field still throws.
