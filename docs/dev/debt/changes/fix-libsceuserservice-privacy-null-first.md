# libSceUserService

## change [sceUserServiceGetPlatformPrivacyWs1]

- [sceUserServiceGetPlatformPrivacyWs1](../../../core/libs/prx/libSceUserService/Export.cpp) (libSceUserService) - the platform privacy setting for an offline user without a linked PSN account is assumed to be 0 (not permitted) with success; actual console privacy querying is not modelled. Firmware 13.60 `libSceUserService.sprx` (SHA-256 `f56b87b4be88f988be50a358a76962ea8cedb9d858777c8737c801e7010beca1`) at `0xa450` returns `0x80960005` for a null output before any other check, then reads setting `0x89c` for the user and writes 1 when the setting with bit 1 cleared equals 1, otherwise 0; read from disassembly, not measured. Return of `0x80960009` (`USER_SERVICE_ERROR_NOT_LOGGED_IN`) for a user who is not logged in is borrowed from `sceUserServiceGetAgeLevel`; the console returns whatever the setting read reports.
