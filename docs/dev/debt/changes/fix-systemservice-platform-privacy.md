# libSceSystemService

## add Functional

- [sceSystemServiceGetPlatformPrivacySetting](../../../core/libs/prx/libSceSystemService/PendingExports.cpp) (libSceSystemService) - follows the 13.60 firmware body (`libSceSystemService.sprx` at 0x2970, read from disassembly, not measured on a console): it returns 0 and writes nothing outside a PS4 process; in a PS4 process it opens the shared event flag `SceUserServiceCommonEventFlag`, polls bit 0 with OR and writes 1 if it is set, and writes 0 if the flag can't be opened. No AnyPS5 module creates that flag and which system process sets its bit 0 on the console is unknown, so a title always reads 0. The console writes through the pointer without a check; an unwritable pointer throws here instead of faulting. MediEvil (CUSA12982 01.02) calls it at 0x79e0d and skips the following setup when the result and the setting are both 0.
