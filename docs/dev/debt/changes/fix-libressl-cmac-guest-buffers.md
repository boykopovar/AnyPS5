# libSceLibreSsl

## add Functional

- [CMAC_Update and CMAC_Final](../../../core/libs/prx/libSceLibreSsl/src/Cmac.cpp) (libSceLibreSsl) - read the message of `CMAC_Update` and write the tag, its length and the cleared tag of `CMAC_Final` through `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch`, staging each block in a wiped host buffer, and call `GuestFault_nid_no_patch` for a non-null message that is not wholly readable or a non-null tag or length that is not wholly writable, since the firmware faults on that pointer; nothing is written before the fault. A failed final still clears the guest tag, as before. The console's fault was not measured.
