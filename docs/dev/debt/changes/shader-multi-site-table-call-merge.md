# shader

## add Functional

- [Merged table call sites](../../../core/shader/recompiler/ControlFlow/src/GraphBuilder.cpp) - a compute shader whose `s_swappc_b64` table calls (at most 64) read the same table through the same registers and swap the same register pair is split as one call: each site branches to a stub that writes its index into the lowest SGPR that no instruction of the program or its callees reads or writes, and one shared `s_swappc_b64` returns to the site that index names. When the merged call does not continue across dispatches on its own, a never-taken branch to the program's third instruction makes the whole program after its first two instructions the continued loop. A program and callees that use every SGPR keep the unsplit path.
