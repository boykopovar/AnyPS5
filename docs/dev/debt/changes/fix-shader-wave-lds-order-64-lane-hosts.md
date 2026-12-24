# shader

## add Functional

- [Wave LDS order on wider hosts](../../../core/shader/recompiler/SpirvBackend/src/SpirvEmitter.cpp) (shader recompiler) - where one host subgroup holds two guest waves (wave32 on GCN cards, whose subgroups have 64 lanes), the LDS accesses of a wave are ordered with a subgroup `OpMemoryBarrier` alone: the two waves can take different branches, so a control barrier would not be valid. SPIR-V then orders the accesses but does not make a lane wait for the others, which relies on the host running its subgroup in lockstep. The barriers are checked in the emitted SPIR-V; no program was run on a host with 64-lane subgroups.
