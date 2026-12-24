# libSceAgcDriver

## add Functional

- [EVENT_WRITE CACHE_FLUSH, BREAK_BATCH and THREAD_TRACE_MARKER](../../../core/libs/prx/libSceAgcDriver/Execution/src/Pm4.cpp) (libSceAgcDriver, opcode 0x46, events 0x06, 0x0e and 0x35) - not measured on a console. `CACHE_FLUSH` is handled like `CACHE_FLUSH_AND_INV_EVENT`. `BREAK_BATCH` ends a batch of the primitive binner, which AnyPS5 does not model, and `THREAD_TRACE_MARKER` marks a thread trace, which cannot run because its start event throws; both do nothing. AMD's [PAL](https://github.com/GPUOpen-Drivers/pal/blob/c5e800072a32f68b6ccc4422936d96167c6e0728/src/core/hw/gfxip/gfx9/gfx9UniversalCmdBuffer.cpp) sends the last two
