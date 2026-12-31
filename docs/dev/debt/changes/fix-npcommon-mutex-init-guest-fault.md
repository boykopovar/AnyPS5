# libSceNpCommon

## change [sce::np::Mutex and sce::np::Cond]

- [sce::np::Mutex and sce::np::Cond](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - call `GuestFault_nid_no_patch` when `Mutex::Lock`, `TryLock` or `Unlock` is called before `Init`, and throw `std::runtime_error` when the kernel call fails (other than busy for `TryLock`), where `libSceNpCommon.sprx` of firmware 13.60 asserts `IsInit()` and `ret == 0` and halts, read from disassembly, not measured on a console. `Cond::Wait` does not check `IsInit` and passes a null mutex, and `Cond::Init` with a null `Mutex` stores the address 8 and counts as initialized, as the module does.
