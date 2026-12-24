# libSceFiber

## change [sceFiberOptParamInitialize]

- [sceFiberOptParamInitialize](../../../core/libs/prx/libSceFiber/Export.cpp) applies an 8-byte alignment rule to every address: a block that is not aligned returns SCE_FIBER_ERROR_ALIGNMENT, where a PS5 (FW 11.60) failed +1, +2 and +4 and accepted +8, +16 and +32, and +3 and +5 to +7 are not measured. A block it cannot write calls `GuestFault_nid_no_patch`: on that console a block at 0x1000 or on a read-only page faults with SIGSEGV and none of its bytes are written. Whether 0x1000 is unmapped there is not measured.
