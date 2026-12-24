# libSceSystemService

## change [libSceSystemService]

- [libSceSystemService](../../../core/libs/prx/libSceSystemService/Export.cpp) - `sceSystemServicePowerTick`, `sceSystemServiceDisableMusicPlayer`, `sceSystemServiceReenableMusicPlayer`, `sceSystemServiceDisableMediaPlay` and `sceSystemServiceReenableMediaPlay` return success and do nothing: the host has no auto power-off timer to reset, no system music player to pause or resume and no system media playback to disable. PPSA01521 calls `sceSystemServiceDisableMediaPlay` during start-up, and its wrappers for both pass no arguments

## change [sceSystemServiceHideSplashScreen, sceSystemServiceLaunchPlayerDialog]

- [sceSystemServiceHideSplashScreen, sceSystemServiceLaunchPlayerDialog](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - AnyPS5 shows no splash screen to hide and has no system UI to open the player dialog in. For a title built with an SDK before 2.50 (`0x02500000`), `sceSystemServiceHideSplashScreen` enables the suspend confirmation dialog flag via the setter `sceSystemServiceEnableSuspendConfirmationDialog` uses (read from local firmware 13.60 `libSceSystemService.sprx` disassembly at `0x800` / `0x13910`, not measured on a console and with no public source, so this SDK cutoff rule is unverified), then returns success without keeping splash state; `sceSystemServiceLaunchPlayerDialog` returns `SYSTEM_SERVICE_ERROR_PARAMETER` for a null parameter and success otherwise, without reading the parameter. All ten titles checked call `sceSystemServiceHideSplashScreen`. Borderlands 4 (PPSA01494), Ghost of Tsushima (PPSA02225), Metal Gear Solid 4 (PPSA18194), MXGP 26 (PPSA30839), Super Meat Boy 3D (PPSA31162), Call of Duty: Black Ops II (PPSA34502) and Steins;Gate Re:Boot (PPSA36591) call `sceSystemServiceLaunchPlayerDialog`

## add Functional

- [sceSystemServiceReportAbnormalTermination](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - refuses a non-null argument with `0x80A10003` (`SYSTEM_SERVICE_ERROR_PARAMETER`) without reading it, and terminates the process through `abort` for a null argument, matching [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/60977b29103452b9681ae10c7a9011d44965bf16/src/SharpProspero/Interop/SystemService/SystemService.cs#L194-L201).
