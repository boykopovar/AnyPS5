# libSceAgcDriver

## add Functional

- [Lazy continued table call parts](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Shaders/ShaderRegistry.cpp) (libSceAgcDriver) - a continued table call builds a callee's program when a lane first calls its target, so that round waits for the build; the state layout is still the union over every callee the table holds, read on each dispatch. Waterfall splits still build every callee when the table is first seen. Labels: code, gpu, tested
