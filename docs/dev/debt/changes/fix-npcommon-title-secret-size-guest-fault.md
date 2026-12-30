# libSceNpCommon

## change [The sce::np::NpTitleSecret constructor from data]

- [The sce::np::NpTitleSecret constructor from data](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - calls `GuestFault_nid_no_patch` when the size is not 128, where `libSceNpCommon.sprx` of firmware 13.60 asserts `size == (128)` and panics, read from disassembly, not measured on a console. `SetSecretData` and `Equals` with a size return `0x80559E11` or false instead, and `ParseHex` / `BuildHex` return only the negative results of `sceNpStrnParseHex` / `sceNpStrBuildHex`, as the module does.
