# shader

## add Functional

- [Table call callees without their addresses in the code](../../../core/shader/recompiler/ControlFlow/src/GraphBuilder.cpp) (shader recompiler) - a callee that comes from a call table is no longer linked with its address as a literal: the compare of the loaded target reads the table entry at the callee's entry offset when the shader runs, so the linked code, the split parts and their state plan are the same when the callees sit at other addresses. The offsets travel in a field of the recompile request ([field](../../../core/shader/recompiler/ControlFlow/src/RequestFields/Field28376LinkedTableLiterals.cpp)). A callee that reads its own program counter still carries its address, and the first run after a change of the table still builds cold.
