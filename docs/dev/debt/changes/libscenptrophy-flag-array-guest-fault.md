# libSceNpTrophy

## change [sceNpTrophySetInfoGetTrophyFlagArray]

- [sceNpTrophySetInfoGetTrophyFlagArray](../../../core/libs/prx/libSceNpTrophy/Export.cpp) - the 64-byte trophy flag input is copied from guest memory before OR-folding its four 16-byte lanes; the 16-byte result is written via a checked guest copy, leaving adjacent output bytes untouched and preserving host `errno`. An unreadable input or unwritable output, including null, calls `GuestFault_nid_no_patch`, because the firmware 13.42 module accesses both directly and faults on null, as its sibling count helpers do; no native argument error code is established. The fault path for inaccessible non-null memory is not native-verified.
