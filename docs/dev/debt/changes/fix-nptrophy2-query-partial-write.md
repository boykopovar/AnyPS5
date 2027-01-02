# libSceNpTrophy2

## add Functional

- [sceNpTrophy2GetGameInfo](../../../core/libs/prx/libSceNpTrophy2/src/GameInfo.cpp), [sceNpTrophy2GetGroupInfo](../../../core/libs/prx/libSceNpTrophy2/src/GroupInfo.cpp) and [sceNpTrophy2GetTrophyInfo](../../../core/libs/prx/libSceNpTrophy2/src/TrophyInfo.cpp) (libSceNpTrophy2) - validating both `details` and `data` with `GuestWritable_nid_no_patch` before copying either out and throwing `std::invalid_argument` with caller `errno` preserved when either is unwritable (including page-straddling outputs) is a host-safety fallback that leaves both outputs untouched on failure; whether the console faults or returns an error on unmapped memory is unmeasured. A concurrent unmap or protection change between validation and copy can still partially write before failing.
