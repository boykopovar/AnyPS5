# shader

## add Functional

- [LDS atomic return order](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvMemoryInstructions.cpp) (shader recompiler) - the order in which the console's gfx1013 applies one wave's returning LDS atomics on one address is not measured; ascending lane order is assumed from runs on gfx1031 and gfx1151. Only MoltenVK sets `SpirvTarget::laneOrderedLdsAtomics`. These keep the host order there: unused results, GDS and flat atomics; per-lane forms in non-compute stages, on host subgroups wider than the wave, and where no barrier scope covers one wave; and programs whose round barriers `SubgroupBarrierInDivergentFlow` finds in per-invocation control flow (recompiled without the option, `[lds-lane-order]` on stderr). Programs that take the 64-bit LDS lock are excluded: their 32-bit atomics keep the host order too. Closes when: measured on gfx1013
