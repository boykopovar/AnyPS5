# shader

## add Functional

- [Descriptor phis behind structurizer guards](../../../core/shader/recompiler/Optimization/src/GotoPhiRefiner.cpp) (shader recompiler) - a T#, S# or V# phi arm is taken as never reaching the use when constant propagation over forward-branch guard flags finds no path from its predecessor; the arm becomes undefined and tables are planned from the other arms. Only boolean phis, logic ops and `SelectU1` are followed; a path a vector or memory value decides counts as possible and still throws.
