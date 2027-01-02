# shader

## add Functional

- [First-lane descriptor paths](../../../core/shader/recompiler/Optimization/src/ResourceTracker.cpp) - when a descriptor web folds a path or finds none, a T# or S# that `v_readfirstlane_b32` reads from per-lane values is split on the path the lanes of the read's EXEC took. The split needs every remaining path choice in one join block and an EXEC written before that block in the same loop pass. A descriptor chosen in two join blocks, or written under an earlier pass's EXEC, still folds to the first descriptor or fails to compile, and a path whose dwords hold the program counter keeps folding. PPSA03396 (The Last of Us Part I) needs the split for six pixel shaders, among them 0x12b6a8f200. Closes when: descriptor webs follow per-lane values under the read's EXEC through every join. Labels: code.
