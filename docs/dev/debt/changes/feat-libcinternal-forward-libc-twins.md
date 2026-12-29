# libSceLibcInternal

## remove Wut42WAe7Rw

## add Functional

- [_new_setup](../../../core/libs/prx/libSceLibcInternal/InventoryExports.cpp) (libSceLibcInternal, NID `KNNNbyRieqQ`) runs libc's export of the same NID, so the limits of the libc `_new_setup` entry apply and the CRT slots it records are libc's. [_ZNSt10filesystem18_Xfilesystem_errorEPKcRKNS_4pathES4_St10error_code](../../../core/libs/prx/libSceLibcInternal/Export.cpp) (NID `Wut42WAe7Rw`) calls libc's `FilesystemErrorTwoPaths` helper after the same null-argument faults as the libc two-path export, so the limits of the libc `std::filesystem::_Xfilesystem_error` entry apply. Neither `libSceLibcInternal.sprx` body was read, so whether it differs from the `libc.prx` ones those entries follow is not known, and no title was seen importing either NID from this library
