# shader

## change [Goto junction Phis]

- [Goto junction Phis](../../../core/shader/recompiler/Optimization/src/GotoPhiRefiner.cpp) are narrowed only where a non-phi instruction below a two-way branch on the junction's Bool goto Phi uses a non-Bool Phi of that junction. Every other arm must be excluded by a constant guard, or by a parallel guard Phi, on every path to the use. An arm whose guard is not a constant is kept. One round follows at most 64 levels of chained junctions and guards, and the pass repeats while a round replaces an operand, up to 32 rounds; a Phi whose arms agree only past 64 levels stays. After the rounds, one pass makes a T#, S# or V# Phi arm undefined when constant propagation over Bool Phis, logic ops and `SelectU1` finds no path from that arm's edge to the handle. The feasibility pass keeps the original descriptor inputs when its work budget is exhausted. A path that a vector or memory value decides counts as possible, and only the Phi the handle reads is narrowed this way, so a stale arm of an inner junction still stops resource planning.

## add Functional

- [Undefined descriptor arms](../../../core/shader/recompiler/IntermediateRepresentation/src/IrProgram.cpp) (shader recompiler) - image table planning refuses a T# assembled across loop iterations. With a carried offset, the dwords need matching Phi blocks, undefined arms in the same places and reads four bytes apart per dword. Distinct runtime reads cannot serve as one carried offset or heap base. Without a carried offset, the offset must dominate each Phi in the descriptor. `ResolveInvariantPhi` skips undefined leaves when the live arms read the same value.
