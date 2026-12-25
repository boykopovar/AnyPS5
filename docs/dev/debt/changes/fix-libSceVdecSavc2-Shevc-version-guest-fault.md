# libSceVdecSavc2

## change [sceSdecGetVersionSw2]

- [sceSdecGetVersionSw2](../../../core/libs/prx/libSceVdecSavc2/Export.cpp) (libSceVdecSavc2) - the prototype and behaviour follow firmware 13.42's libSceVdecSavc2.sprx, read from disassembly and run under an emulator, not measured on a console: it takes a `uint32_t*`, writes 0x13590001 there unless the pointer is null, and returns nothing. The .native variant of the firmware module writes 0x06000000 instead and is not implemented here. Firmware 13.42 checks only for null and stores directly, so a null pointer is ignored and an unwritable non-null pointer calls `GuestFault_nid_no_patch`.

# libSceVdecShevc

## change [sceSdecGetVersionSwHevc]

- [sceSdecGetVersionSwHevc](../../../core/libs/prx/libSceVdecShevc/Export.cpp) (libSceVdecShevc) - the prototype and behaviour follow firmware 13.42's libSceVdecShevc.sprx, read from disassembly and run under an emulator, not measured on a console: it takes a `uint32_t*`, writes 0x13590001 there unless the pointer is null, and returns nothing. The .native variant writes the same value and is not implemented here. Firmware 13.42 checks only for null and stores directly, so a null pointer is ignored and an unwritable non-null pointer calls `GuestFault_nid_no_patch`.
