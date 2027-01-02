# shader

## add Build

- System-dependency builds do not receive the [bundled shift folding fix](../../../core/shader/recompiler/PatchSpirvTools.cmake) for an AND of a 64-bit shift by a 32-bit constant. Their installed SPIRV-Tools package needs [upstream #6504](https://github.com/KhronosGroup/SPIRV-Tools/pull/6504), first released in v2026.2; without it, a build with assertions aborts in `Constant::GetU64` while it optimizes shaders that use such a shift, and a Release build reads past the end of the constant. Remove the build-directory `folding_rules.cpp` replacement when the pinned source includes that change.
