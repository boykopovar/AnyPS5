# libSceAgc

## change [sceAgcFuseShaderHalves_0200 null arguments]

- [sceAgcFuseShaderHalves_0200 null arguments](../../../core/libs/prx/libSceAgc/Misc/src/ShaderFusion.cpp) (libSceAgc) - a hull pair with a null `scratch_mem` is fused into the back half's register table in place, because a title that passes null scratch binds the back half afterwards; a back table that is not guest-writable keeps the result in a library-owned table returned in `fused_result`, and a repeated call that finds the back table already fused returns it unchanged. The console's result is not measured. A geometry pair with a null `scratch_mem` and a half whose `specials` is null throw before the stage check.
