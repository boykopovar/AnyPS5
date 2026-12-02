# shader

## add Functional

- [Shader disk cache budget](../../../core/shader/recompiler/ShaderCacheBudget.cpp) (shader recompiler) - the 32 GiB cap (`ANYPS5_SHADER_CACHE_MAX_MIB`) and keeping one other version (`ANYPS5_SHADER_CACHE_KEEP_VERSIONS`) are not measured against a working set: a cold PPSA38500 boot wrote about 51 GiB in an hour per `APS5_*` switch set, so a first boot evicts its own earliest entries. Recency is the file's write time, refreshed once per run on load, so entries loaded only by older builds or another process age from their last write. Each process enforces the cap from its own index, so processes sharing a folder can exceed it until the next start. A folder counts as in use for an hour after its `last-used` stamp; older builds stamp only at start, so on Linux a folder one of them has used for over an hour can be removed while it runs. Closes when: the defaults come from a measured working set.
