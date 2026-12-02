# libSceAgcDriver

## add Functional

- [Split table call targets](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Shaders/ShaderRegistry.cpp) (libSceAgcDriver) - a split or continued table call takes up to 2048 distinct targets, past the 1073 of PPSA01317's table at 0x120aed7f00 and within half of the 4096-entry callee read cache; more targets, or more than 64 MiB of callee code, throw their own refusals instead of the 64-target link refusal, and so does a table call over 64 targets that neither splits nor continues. A waterfall split still builds every callee of a new table on the host when the table is first seen, and each dispatch rereads and hashes every callee. Labels: code, gpu, title, tested
