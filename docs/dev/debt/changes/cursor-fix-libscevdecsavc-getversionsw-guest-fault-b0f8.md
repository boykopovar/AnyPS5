# libSceVdecSavc

## change [sceSdecGetVersionSw]

- [sceSdecGetVersionSw](../../../core/libs/prx/libSceVdecSavc/Export.cpp) (libSceVdecSavc) - the prototype and behaviour follow firmware 13.42's libSceVdecSavc.sprx, read from disassembly and run under an emulator, not measured on a console: it takes a `uint32_t*`, writes 0 there unless the pointer is null, and returns nothing. Firmware 13.42 checks only for null and stores directly, so a null pointer is ignored and an unwritable non-null pointer is a guest fault.
