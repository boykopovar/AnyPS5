# libSceAgcVsh

## change sceAgcSuspendPointAndCheckStatus

- [sceAgcSuspendPointAndCheckStatus](../../../core/libs/prx/libSceAgcVsh/Export.cpp) - faults through `GuestFault_nid_no_patch` on every call. In firmware 4.03 `libSceAgcVsh.sprx` its body is the module's reporter trap (call report, `int 0x41`, return 0, 0x2b bytes); the firmware 13.42 comparison in [#13815](https://github.com/boykopovar/AnyPS5/issues/13815) also lists it among the 24 trap exports. Its parameterless declaration stays unverified; the trap body reads no arguments.

## change 23 more exports whose firmware Vsh bodies are the same reporter trap

- The other 23 reporter-trap exports (`sceAgcAcbAcquireMem`, `sceAgcAcbAtomicGds`, `sceAgcAcbAtomicMem`, `sceAgcAcbCopyData`, `sceAgcAcbDmaData`, `sceAgcAcbJump`, `sceAgcAcbPrimeUtcl2`, `sceAgcAcbResetQueue`, `sceAgcAcbRewind`, `sceAgcAcbSetFlip`, `sceAgcAcbSetMarker`, `sceAgcAcbWaitRegMem`, `sceAgcAcbWaitUntilSafeForRendering`, `sceAgcAcbWriteData`, `sceAgcCbMemSemaphore`, `sceAgcDcbAtomicGds`, `sceAgcDcbContextStateOp`, `sceAgcDcbResetQueue`, `sceAgcDcbSetFlip`, `sceAgcDcbWaitUntilSafeForRendering`, `sceAgcGetRegisterDefaults`, `sceAgcGetRegisterDefaultsInternal`, `sceAgcSuspendPoint`) fault through `GuestFault_nid_no_patch`; the shared `libSceAgc` implementation files build their trap bodies when compiled for `libSceAgcVsh` through the [module source list](../../../core/libs/prx/libSceAgcVsh/CMakeLists.txt). The firmware prints `line %d: %s() is not allowed to be called from agc vsh.` before `int $0x41`; the host reproduces the fault, not that message.
