# libSceAgcDriver

## add Functional

- [SplitWaveGroups wave base checks](../../../core/libs/prx/libSceAgcDriver/tests/execution/SplitWaveGroups.cpp) skip on a host subgroup narrower than 32 lanes. Their wave64 programs store a `v_readfirstlane_b32` of the thread index as the guest wave's base, and the [narrow `v_readfirstlane_b32` exchange](../../../core/shader/recompiler/Recompiler.cpp) covers only wave32 programs, so a wave64 one broadcasts within the host subgroup: on lavapipe's 8-lane subgroups thread 8 reads 8 instead of 0. The split form never applies on such a host, and the 128-thread split table call check still runs there. Closes when: a wave64 `v_readfirstlane_b32` returns the guest wave's first lane on a host subgroup narrower than 32 lanes.
