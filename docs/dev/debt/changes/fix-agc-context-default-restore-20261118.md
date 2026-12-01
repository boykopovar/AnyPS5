# libSceAgc

## change agcbuild_DcbContextStateOp_b

- [sceAgcDcbContextStateOp and sceAgcDcbContextStateOp_0100](../../../core/libs/prx/libSceAgc/DcbState/src/ContextState.cpp) (libSceAgc) - Synchronization, shadow modes and packet differences outside the measured operation 1 and modelled operation 0 remain incomplete. Operation 0 loads the initialized context defaults, capturing the backing before a growth callback. Its packet and callback behavior follow PPSA06652's bundled compatibility module. Missing initialization or invalid buffer bounds throw. Unversioned operation 1 emits the measured CONTEXT_CONTROL and CLEAR_STATE push (agcbuild_DcbContextStateOp_b); its size query still reports 108 bytes. Operations above 3 throw, while the console oracle records a CLEAR_STATE packet and a null result. Platform registration and driver-provided defaults remain incomplete.

## remove KytyPS5 returns nullptr for an operation above 3
