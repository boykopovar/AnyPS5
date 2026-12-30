# libSceNpCommon

## change [sce::np::EventFlag]

- [sce::np::EventFlag](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - calls `GuestFault_nid_no_patch` when `Set`, `Poll`, `Wait`, `Clear` or `Cancel` is called before `Create` or `Open`, where `libSceNpCommon.sprx` of firmware 13.60 asserts `IsInit()` and panics, read from disassembly, not measured on a console. `Set` and `Clear` call the kernel directly, `Cancel` returns the result of `sceNpCancelEventFlag` and discards the waiter count, and `Wait` with a timeout of 0 waits without a timeout, as the module does.
