# libSceAgc

## change agcbuild_DcbContextStateOp_b

- [sceAgcDcbContextStateOp and sceAgcDcbContextStateOp_0100](../../../core/libs/prx/libSceAgc/DcbState/src/ContextState.cpp) (libSceAgc) - Nondefault shadow modes and versioned operations 1 to 3 remain incomplete. Unversioned operation 3 emits CONTEXT_CONTROL, CLEAR_STATE push and the default CX load, using independent reservations. Prior writes survive failure. Operation 0 captures its default backing before growth. These two paths follow PPSA06652's bundled compatibility module. Operation 1 emits the measured CONTEXT_CONTROL and CLEAR_STATE push (agcbuild_DcbContextStateOp_b). The size query retains 108 and 128 bytes for operations 1 and 3. Invalid host buffers and operations above 3 throw; the console oracle recorded CLEAR_STATE and null for operations above 3. Platform registration and driver-provided defaults remain incomplete.

## remove KytyPS5 returns nullptr for an operation above 3
