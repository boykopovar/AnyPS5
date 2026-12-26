# shader

## add Functional

- [Half-wave scans in loops](../../../core/shader/recompiler/SpirvBackend/src/SpirvAlu/SpirvAluEmitterMath.cpp) (recompiler) - a loop scan whose mask selects the saved EXEC bit or the stored mask words on each incoming edge of a constant-armed flag Phi builds, including when the mask's Phis are outside the loop header: the selected bit or the selected words' Phis are proved for that edge. A select whose arms reach the flag's junction only through Phis of another block still throws.
