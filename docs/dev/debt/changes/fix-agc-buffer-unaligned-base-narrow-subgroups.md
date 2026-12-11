# shader

## add Functional

- On a host subgroup narrower than the wave, [raw buffer stores](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) of different lanes to the same bytes do not follow guest program order: the host does not order stores of different invocations, and on lavapipe with 8-lane subgroups a lane's aligned-down dword store was observed to land after the previous lane's later byte, short and format stores at the 8-lane boundaries of a wave32. [BufferUnalignedBase.cpp](../../../core/libs/prx/libSceAgcDriver/tests/execution/BufferUnalignedBase.cpp) accepts either value wherever two lanes store to the same byte on such a subgroup.
