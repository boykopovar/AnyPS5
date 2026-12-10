# libSceAgc

## change operation 1 writes the console's `CONTEXT_CONTROL`
- [sceAgcDcbContextStateOp](../../../core/libs/prx/libSceAgc/DcbState/src/ContextState.cpp) (libSceAgc) - operation 1 writes the console's `CONTEXT_CONTROL` (load 0, shadow `0x80018001`) and `CLEAR_STATE` 1 and returns the first packet, as measured by `agcbuild_DcbContextStateOp_b`; `sceAgcDcbContextStateOpGetSize(1)` still reports KytyPS5's 108 bytes, more than the 20 written. Operations 0, 2 and 3 delegate to `sceAgcDcbContextStateOp_0100` (same packets as KytyPS5's `AgcDcbContextStateOp`) and were not compared with a real console. For operations above 3 it writes only `CLEAR_STATE` with the low two bits of the operation and returns null (`_a`, `_c`: 1 and 2, which do not tell a 2-bit from a 4-bit mask; the 2-bit mask is taken here), as measured by `agcbuild_DcbContextStateOp_a` and `_c`; `sceAgcDcbContextStateOp_0100` returns null without writing for such operations, as KytyPS5's `AgcDcbContextStateOp` does.

## remove KytyPS5 returns nullptr for an operation above 3, here it throws
