# libSceAppContent

## add Functional

- [App metadata missing](../../../core/libs/prx/libSceAppContent/Export.cpp) (libSceAppContent) - a title whose `app0` has neither `sce_sys/param.json` nor `sce_sys/param.sfo` makes `parseParams` (`core/libs/prx/libkernel/AppMetadata/src/AppMetadata.cpp:58-61`) throw `std::runtime_error`, which `sceAppContentAppParamGetInt` (IDs 1-4) and `sceAppContentDownloadDataGetAvailableSpaceKb` on `/download0` do not catch, so it reaches `std::terminate` and aborts the host with SIGABRT (exit 134). Present-but-unparseable metadata throws the same way: `param.json` whose root is not an object (`ParamJsonParser.cpp:300`) and one without `titleId` (`ParamJsonParser.cpp:302`). The console's result for these states is unmeasured. Closes when: measured on a PS5
