# libSceNpManager

## change [sceNpIsPlusMember and sceNpSetContentRestriction]

- [sceNpIsPlusMember and sceNpSetContentRestriction](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - the signatures and checks follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/a808e76/src/core/libraries/np/np_manager.cpp): a null output or restriction is `INVALID_ARGUMENT`, a restriction size other than 0x18 is `INVALID_SIZE` (0x80550011), and a negative default age, more than 256 age restrictions or a count without an array is `INVALID_ARGUMENT`. Any user is reported as not a Plus member, and a valid restriction is accepted and not stored. The 0x18-byte restriction is read through a checked copy; an unreadable non-null restriction calls `GuestFault_nid_no_patch`. The age-restriction array is not read. Not measured on a PS5
