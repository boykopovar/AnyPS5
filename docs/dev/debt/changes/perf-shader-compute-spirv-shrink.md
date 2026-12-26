# shader

## add Functional

- [Spanned layout cost](../../../core/shader/recompiler/SpirvBackend/src/SpirvFlowEmitter.cpp) (shader recompiler) - no cost model decides whether a wave64 compute program runs faster as spanned waves than as two lanes per invocation; every program whose barriers pass `SpannedBarrierInDivergentFlow` is spanned. `PlanSpannedUniformBranches` broadcasts scalar branch conditions through a spanned ballot, which waits on a workgroup barrier where two lanes need none, so programs that fell back before now pass. One of them ran 18 % slower per dispatch (4.4 to 5.2 ms, RTX 4080 SUPER) while four others that stopped falling back or were spanned already ran 2 to 43 % faster. The cause of the slower one was not isolated

- [Spanned layout retry](../../../core/shader/recompiler/Recompiler.cpp) (shader recompiler) - the convergence check reads the finished SPIR-V, so a program it rejects is emitted twice, once spanned and once with two lanes. Workgroups of several waves are tried too, and `PlanSpannedUniformBranches` does not broadcast their branch conditions, so many of them are rejected: 50 programs of one measured scene. The extra emission time was not measured, and nothing predicts the rejection from the IR
