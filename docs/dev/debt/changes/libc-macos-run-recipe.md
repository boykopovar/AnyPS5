# libc

## change [Run recipe]

- [Run recipe](../../../core/libs/prx/libc/src/RunReport.cpp) (libc) - the Windows capture (`GetEnvironmentStringsW`, UTF-8 conversion) has not been run, and the config file name list covers only `ANYPS5_INPUT_CONFIG`; other configuration inputs are not recorded. `anyps5-recipe.json` records argv and the ANYPS5 variables as the process received them, a name given twice with its first value, as `getenv` reads it. The `child-recipe-capture` test covers the Linux and macOS capture; on macOS it was run under Rosetta.
