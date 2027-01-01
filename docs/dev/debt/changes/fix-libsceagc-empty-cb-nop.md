# libSceAgc

## add Functional

- [sceAgcCbNop](../../../core/libs/prx/libSceAgc/Cb/src/Sync.cpp) (libSceAgc) - 0 dwords returns null and writes nothing, as [obSCEne measured](https://github.com/project-oops/obSCEne/blob/de5efc406319ade18df00654025494804405a7fb/reports/hardware/report-20261014-004800.log) on a PS5 with system software 12.40 (payload process, three runs; a title process may differ). Not measured: a null command buffer and more than 0x4001 dwords, which throw here
