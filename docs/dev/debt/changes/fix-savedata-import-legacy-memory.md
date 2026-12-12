# libSceSaveData

## change neither is read, so memory saved through that library is not found

- [libSceSaveData](../../../core/libs/prx/libSceSaveData/CMakeLists.txt) is built from the libSceSaveData.native sources, so a title that imports save data from either library gets the same functions. Save-data memory setup imports a missing current slot from the older implementation's `_sd/sce_sdmemory/<user>/memory.dat` or `_sd/sce_sdmemory<N>/<user>/memory.dat` for slots 1 to 3. It preserves any existing current slot and leaves the old file in place. The old parameter sidecars and mount aliases in `_sd/_aliases` are still unread.
