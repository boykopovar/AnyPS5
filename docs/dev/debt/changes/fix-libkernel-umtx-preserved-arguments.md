# libkernel

## add Functional

- [`_umtx_op` return registers](../../../core/libs/prx/libkernel/SyncOnAddress/src/SyncOnAddress.cpp) - the register preservation contract on PS5 is unmeasured. A shipped guest wait wrapper reads RDI and RSI after the call. Linux can preserve both with `APS5_UMTX_PRESERVE_ARGUMENTS=1`. Closes when: measured on a PS5 across success and error returns
