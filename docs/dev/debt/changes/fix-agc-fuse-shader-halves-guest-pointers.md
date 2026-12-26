# libSceAgc

## add Functional

- [sceAgcFuseShaderHalves_0200 guest pointers](../../../core/libs/prx/libSceAgc/Misc/src/ShaderFusion.cpp) (libSceAgc) throws `std::invalid_argument` when a half header cannot be read, or when the fused shader or its register memory is not writable, before anything is written; this covers the hull and the geometry path. SDK function without source: the console behavior and the error value are chosen, not measured. Only the two `Shader` headers are read through `GuestCopyIn_nid_no_patch`; the special registers, the register lists and the code are still read directly.
