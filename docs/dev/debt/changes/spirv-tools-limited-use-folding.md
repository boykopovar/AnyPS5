# shader

## add Build

- The bundled [SPIRV-Tools build](../../../core/shader/recompiler/PatchSpirvTools.cmake) replaces `fold.cpp` with a build-directory copy whose `InstructionFolder` skips folding and simplifying instructions whose result type contains a limited-use 8- or 16-bit integer or 16-bit float without the matching `Int8`, `Int16`, or `Float16` capability under `Shader`. That keeps `CCPPass` and `SimplificationPass` active on storage-only narrow-type shaders without materializing illegal narrow constants (`#1276`). System-dependency builds do not receive the patch and fall back to skipping those passes through `HasLimitedUseTypes` until their installed SPIRV-Tools package carries an equivalent guard. Remove the patch when the pinned dependency guards limited-use constant folding.
