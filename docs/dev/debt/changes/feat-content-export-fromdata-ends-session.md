# libSceContentExport

## add Functional

- [sceContentExportFromData end state](../../../core/libs/prx/libSceContentExport/Export.cpp) (libSceContentExport) - when it returns past the session check, with success or an error, the session ends, so GetProgress then answers 100 (`0x809D3002` below SDK 6.00) instead of throwing. The firmware 9.20 [reading](https://github.com/boykopovar/AnyPS5/issues/25863#issuecomment-7136157911) lists a store of state 2 (export ended, success or failure) at `0x137d`, after the state-5 and state-6 stores at `0x1067` and `0x12de` around this export's chunk-writer call at `0x118f`. That routine was not read as this export's by name. A running export's progress is not tracked, and a session finished and started again during the callbacks is left as it is. Temporary names add the slot's start count to the session pointer, so that session writes its own files.
