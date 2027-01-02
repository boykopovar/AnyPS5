# libSceAgcDriver

## add Functional

- [Unused fields of indirect multi draws, and register writes of no values](../../../core/libs/prx/libSceAgcDriver/Execution/src/Pm4.cpp) (libSceAgcDriver) - a multi draw without the count-indirect bit ignores its count address, one of at most one record ignores its stride, and a `SET_SH_REG`, `SET_CONTEXT_REG` or `SET_UCONFIG_REG` packet with only an offset writes no register. That console builders write the count address with the bit clear and the empty register packet is measured (prosper's `agcbuild.golden.tsv`, 2026-10-08); that the GPU ignores them is assumed
