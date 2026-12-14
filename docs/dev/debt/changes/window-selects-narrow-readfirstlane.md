# libSceAgcDriver

## add Functional

- [WindowSelects execution control](../../../core/libs/prx/libSceAgcDriver/tests/execution/WindowSelects.cpp) uses lane-local arithmetic for the program without a register window. The previous control combined a wave64 `v_readfirstlane_b32` of the thread index with the output; on an 8-lane host subgroup the broadcast produces 8 at thread 8 instead of the expected guest-wave base 0. `EmitReadFirstLane` uses the host ballot/shuffle, while two-lane emulation is selected only for a 32-lane host and spanned waves require full-subgroup support. Full wave64 read-first-lane semantics on narrower hosts remain a separate recompiler gap. Closes when: a focused wave64 broadcast test passes on an 8-lane host.
