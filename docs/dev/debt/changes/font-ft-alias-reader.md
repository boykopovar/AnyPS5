# libSceFontFt

## add Functional

- [Alias table reads](../../../core/libs/prx/libSceFontFt/Export.cpp) (libSceFontFt) - the [alias test](../../../core/libs/tests/GuestFontFtAliases.cpp) walks the 0x2020-byte alias table newest-first with exact alias matching and resolves registered names to their stored paths, covering both the path and font-ID registration paths. No 4.03 module (libSceFontFt, libSceFont, libSceFontGs, libSceWkFontConfig) reads the table and no checked title uses aliases, so a console read order is unmeasured and no production consumer exists yet.
