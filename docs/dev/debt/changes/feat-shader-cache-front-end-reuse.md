# shader

## change [Shader disk cache source version]

- [Shader disk cache source version](../../../core/shader/recompiler/ShaderCacheVersion.cmake) - any edit to a hashed recompiler file reruns every cached shader's front end (3-5% of a translation on PPSA22969 and PPSA38500), even for edits that cannot change one, and an edit to a file in `shader_cache_final_step_sources` ([SpirvOptimizer.cmake](../../../core/shader/recompiler/SpirvOptimizer.cmake)), a SPIRV-Tools or SPIRV-Headers bump, a compiler or flags change or an `EntryLayoutVersion` bump empties the cache; a `FormatVersion` bump costs what a front-end edit costs. The split is checked only through quoted includes, build-script `include()` and the link of `shader_cache_final_step_closure_tests`; a final step reading a file another way is not caught. Driver sources outside the recompiler are not hashed: their recompiler calls are only checked against `shaderCacheReviewedNames`; a driver change to a `RecompileRequest` field's meaning that keeps its value keeps a stale cache.

## add Functional

- [Prebuilt packs from another front end](../../../core/shader/recompiler/ShaderCachePack.cpp) (shader recompiler) - a pack or loose prebuilt entry written under another front-end version is skipped like an absent entry; its final SPIR-V is not offered for reuse.

# libSceAgcDriver

## add Functional

- [Pipeline cache file across front-end changes](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineCache.cpp) (libSceAgcDriver) - `vk-pipelines-*.bin` lives in the folder named by the final step's version, so it is kept across front-end changes and grows by the pipelines of shaders whose SPIR-V changed until the folder changes. The driver hits it only on identical SPIR-V and state; its size over many front-end changes is not measured.
