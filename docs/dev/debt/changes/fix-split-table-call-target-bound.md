# libSceAgcDriver

## add Functional

- [Split table call targets](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Shaders/ShaderRegistry.cpp) (libSceAgcDriver) - a split or continued table call takes any number of distinct targets; more than 64 MiB of callee code in one table throws its own refusal instead of the 64-target link refusal, and so does a table call over 64 targets that neither splits nor continues. Every callee of a new table is still built on the host when the table is first seen, and each dispatch rereads and hashes every callee (about 1.2M dwords for PPSA01317's 1073-target table at 0x120aed7f00). Labels: code, gpu, title, tested
