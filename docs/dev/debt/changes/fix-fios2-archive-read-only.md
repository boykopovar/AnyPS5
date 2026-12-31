# libSceFios2

## add Functional

- [Writes to archived files](../../../core/libs/prx/libSceFios2/src/PathOperations.cpp) (libSceFios2) - a path based write, truncate, delete or rename that names a file of a mounted archive returns `SCE_FIOS_ERROR_READ_ONLY`, as `sceFiosFHOpen` for writing does; the console result is not measured. Deleting an archived directory is not refused and reaches the host path.
