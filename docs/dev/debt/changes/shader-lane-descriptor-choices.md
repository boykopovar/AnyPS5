# shader

## add Functional

- [Per-lane descriptor choices](../../../core/shader/recompiler/Optimization/src/ResourceTracker.cpp) (shader recompiler) - a T# or S# that each lane picks with no branch (`v_cndmask_b32`) before `v_readfirstlane_b32` or `v_readlane_b32` reads it is split into one read per choice only when every choice is rebuilt from user data, the SRT and uniform operations, and every dword comes from the same lane and the same pick; other such reads throw. V#s, image stores and image atomics picked this way throw too, as does a pick made in the two halves of a branch over registers that held another value. Not measured on hardware. Labels: code, tested
