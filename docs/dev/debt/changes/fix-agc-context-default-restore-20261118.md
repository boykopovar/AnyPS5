# libSceAgc

## change agcbuild_DcbContextStateOp_b

- [sceAgcDcbContextStateOp and sceAgcDcbContextStateOp_0100](../../../core/libs/prx/libSceAgc/DcbState/src/ContextState.cpp) (libSceAgc) - Nondefault shadow modes and versioned operations 1 to 3 remain incomplete. Unversioned operation 3 emits CONTEXT_CONTROL, CLEAR_STATE push and the default CX load, using independent reservations. Prior writes survive failure. Operation 0 captures its default backing before growth. These two paths follow PPSA06652's bundled compatibility module. Operation 1 emits the measured CONTEXT_CONTROL and CLEAR_STATE push (agcbuild_DcbContextStateOp_b). The size query retains 108 and 128 bytes for operations 1 and 3. Invalid host buffers throw. For operations above 3 the unversioned function writes only CLEAR_STATE with the low two bits of the operation and returns null, as measured by agcbuild_DcbContextStateOp_a and _c (1 and 2, which do not tell a 2-bit from a 4-bit mask; the 2-bit mask is taken here); the versioned one returns null without writing. Platform registration and driver-provided defaults remain incomplete.

## remove KytyPS5 returns nullptr for an operation above 3
