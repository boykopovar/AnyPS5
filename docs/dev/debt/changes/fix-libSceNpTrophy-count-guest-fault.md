# libSceNpTrophy

## change [sceNpTrophyGroupArrayGetNum, sceNpTrophyNumInfoGetTotal and sceNpTrophySetInfoGetTrophyNum]

- [sceNpTrophyGroupArrayGetNum, sceNpTrophyNumInfoGetTotal and sceNpTrophySetInfoGetTrophyNum](../../../core/libs/prx/libSceNpTrophy/Export.cpp) (libSceNpTrophy) - unreadable inputs, including null and boundary-crossing pointers, call `GuestFault_nid_no_patch` instead of faulting in the host, as the 13.42 module faults on null. No console argument-error code is established. Guarded reads cover exactly 4, 16 and 64 bytes respectively; successful queries preserve host `errno`.
