# shader

## add Functional

- [Whole-window buffers](../../../core/shader/recompiler/Optimization/src/ResourceTracker.cpp) (shader recompiler) - a compute program that loads, stores or runs atomics through a V# whose known descriptor bits prove TYPE 0 and at least 0xffffffff bytes reaches it by GPU address, as the exact ranges such a view uses are not known before the dispatch. A load then reads the import's older bytes where a storage image has results pending (`APS5_BDA_FLUSH=1` stores them first), and an access throws where memory is not imported in place (past `APS5_HOST_IMPORT_MIB`, or refused by the driver) or not mapped. Unproven TYPEs or sizes, coherent two-dword accesses and graphics stages keep the storage buffer, which marks the whole view written and stores every image pending under it. Seen in PPSA15246; only an RTX 3060 on Windows was measured. Closes when: a storage buffer view reports the ranges a dispatch reads and writes through it.
