# libSceNgs2.native

## add Unknown function info

- [NGS2 allocator handler failure](../../../core/libs/prx/libSceNgs2.native/src/System.cpp) (libSceNgs2.native) - `sceNgs2SystemCreateWithAllocator` and `sceNgs2RackCreateWithAllocator` return a negative `alloc_handler` result unchanged, leave the handle unwritten and do not call `free_handler`, as shadPS4 does ([system](https://github.com/shadps4-emu/shadPS4/blob/620a7e1348746cca129265ced1e489e5c127bc5a/src/core/libraries/ngs2/ngs2_impl.cpp#L1009-L1012), [rack](https://github.com/shadps4-emu/shadPS4/blob/620a7e1348746cca129265ced1e489e5c127bc5a/src/core/libraries/ngs2/ngs2_impl.cpp#L1117-L1120)); not measured on a console. A positive result still throws: shadPS4 takes it as success, and what the module does with it is unknown.
