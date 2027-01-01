# libScePlayGo

## change when the dump has no `playgo-chunk.dat` or `playgo-scenario.json`, `APS5_PLAYGO_UNLISTED_CHUNKS` may list

- [libScePlayGo](../../../core/libs/prx/libScePlayGo/Export.cpp) - without a package chunk table or XML chunk definitions, an explicit list in `APS5_PLAYGO_UNLISTED_CHUNKS` supplies the installed IDs, including when a scenario, FICM or hash-table file is present. Chunk 0 is included. The IDs come from the user, and the console's result for such incomplete metadata is unverified.
