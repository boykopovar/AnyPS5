# shader

## add Functional

- [Half-wave scans in loops](../../../core/shader/recompiler/SpirvBackend/src/SpirvAlu/SpirvAluEmitterMath.cpp) can still refuse a scan whose mask depends on a Phi outside the loop header. The scan proves each incoming edge using the header's constant flag to select the saved EXEC bit or the stored mask words for that edge.
