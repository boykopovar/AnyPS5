# libSceAgcDriver

## add Functional

- [Frame capture of GPU-visible host ranges](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - readable GPU-visible allocations outside the guest arena (the AMM mapper window among them) whose pages are not covered by the write watch hash each 4 KiB page at the snapshot and compare it before every memory delta, reading every such page once per delta; where the write watch covers them, it lists their stores instead and GPU stores into those pages are not recorded because the replay runs the GPU work again. `Section` ranges still get no deltas, and an allocation freed and registered again at a captured address is not copied again; only its later stores reach the capture. Closes when: section ranges are compared too and a re-registered allocation is copied as a new range.
