# libSceSocialScreen

## add Functional

- [sceSocialScreenSetMode, sceSocialScreenConfigureSeparateMode, sceSocialScreenSetIgnoreSeparateMode and sceSocialScreenGetIgnoreSeparateMode](../../../core/libs/prx/libSceSocialScreen/Export.cpp) (libSceSocialScreen) - take the arguments and make the checks of firmware 13.42's [reading](https://github.com/boykopovar/AnyPS5/issues/21883#issuecomment-6947583960) (disassembly only, not measured on a console). After the state check (`0x81440001`) each refuses with `0x81440003`: SetMode a mode other than 1 or 2; ConfigureSeparateMode a null parameter, a 32-bit `+0x0` other than 1 or 2, or a non-zero byte in `+0x4`-`+0x1f`; SetIgnoreSeparateMode a value above 1 (unsigned); GetIgnoreSeparateMode a null output. Past the checks each calls the SocialScreen service, whose answer was not read, and throws. An unreadable ConfigureSeparateMode parameter answers `0x81440003`, a host-safety fallback.
