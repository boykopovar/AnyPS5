# shader

## change [V#, T# or S#]

- A [V#, T# or S#](../../../core/shader/recompiler/Optimization/src/SrtWalker/SrtDescriptorEvaluation.cpp) loaded through a null or unmapped pointer read from memory is zero when the work is recorded, and the capture throws if the load runs and no flat SRT slot records it. A load that a known branch skips is left out of the record, even when the descriptor belongs to a copied image access the capture cannot rule out.
