# libSceAgcDriver

## add Functional

- [Split table call targets](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Shaders/ShaderRegistry.cpp) (libSceAgcDriver) - a split or continued table call takes as many distinct targets as fit in 64 MiB of callee code; more callee code throws its own refusal instead of the 64-target link refusal, and so does a table call over 64 targets that neither splits nor continues. A waterfall split still builds every callee of a new table on the host when the table is first seen, and each dispatch rereads and hashes every callee. Labels: code, gpu, title, tested
