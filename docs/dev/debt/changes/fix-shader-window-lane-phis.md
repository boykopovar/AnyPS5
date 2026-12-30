# shader

## add Functional

- [Lane spills that meet inside a relative-addressing window](../../../core/shader/recompiler/Optimization/src/ReadLaneEliminator.cpp) (shader recompiler) - a `v_readlane_b32` of a lane that holds different scalars on different paths is resolved when the paths meet before the relative-addressing window takes the register: the vector phi there gets a scalar phi beside it. Where they meet inside the window there is no phi, and the read stays a run-time one. A descriptor dword spilled that way stops the program with `is not a valid runtime value`, and a lane past the host subgroup stops a wave64 program that runs at one lane per invocation. A lane that some path reaches without a `v_writelane_b32` stays a run-time read too. Closes when: `LaneFlow` merges the stores of a slot into a phi of its own. Labels: code.
