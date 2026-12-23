# libSceFreeTypeOt

## add Unknown function info

- [FT_Raccess_Get_DataOffsets](../../../core/libs/prx/libSceFreeTypeOt/src/Raccess.cpp) (libSceFreeTypeOt) - the count and offsets outputs are written through GuestCopyOut_nid_no_patch and an unwritable pointer faults with GuestFault_nid_no_patch, as the FreeType 2.4.12 source it derives from writes them without a check. count is written first and offsets last, so a faulting offsets pointer leaves count written; the tables allocated for the call are freed first, which the old NULL offsets path did not do. Console behavior is unmeasured.
