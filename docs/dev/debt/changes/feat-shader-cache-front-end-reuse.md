# shader

## change [Shader disk cache source version]

- [Shader disk cache source version](../../../core/shader/recompiler/ShaderCacheVersion.cmake) - any edit to a hashed recompiler file runs the front end of every cached shader again (3-5% of a translation on PPSA22969 and PPSA38500), including edits that cannot change a translation, and an edit to a file in `shader_cache_final_step_sources` ([SpirvOptimizer.cmake](../../../core/shader/recompiler/SpirvOptimizer.cmake)), a SPIRV-Tools or SPIRV-Headers bump, a compiler or flags change or a `FormatVersion` bump empties the cache. The split is checked only through quoted includes, build-script `include()` and the link of `shader_cache_final_step_closure_tests`; a final step that read a file another way would not be caught. Driver sources outside the recompiler are not hashed: their recompiler calls are only checked against `shaderCacheReviewedNames`, so a driver change that alters a `RecompileRequest` field's meaning without changing its value keeps a stale cache.

## add Functional

- [Specialized modules after a front-end change](../../../core/shader/recompiler/Recompiler.cpp) (shader recompiler) - a specialized module is keyed by the content hash of its variant's final SPIR-V, but the specialization code is front-end code, so a module written under another front-end version is specialized and optimised again even when its variant's SPIR-V was kept; that runs SPIRV-Tools twice per module. Reusing it needs a fingerprint of each optimiser input of `specializeWords`, as variants have.
- [Prebuilt packs from another front end](../../../core/shader/recompiler/ShaderCachePack.cpp) (shader recompiler) - a pack or loose prebuilt entry written under another front-end version is skipped like an absent entry; its final SPIR-V is not offered for reuse.

# libSceAgcDriver

## add Functional

- [Pipeline cache file across front-end changes](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - `vk-pipelines-*.bin` lives in the folder named by the final step's version, so it is kept across front-end changes and grows by the pipelines of shaders whose SPIR-V changed until the folder changes. The driver hits it only on identical SPIR-V and state; its size over many front-end changes is not measured.
