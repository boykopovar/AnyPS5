# libSceSaveData.native

## change [sceSaveDataGetSaveDataMemory, sceSaveDataSetSaveDataMemory, sceSaveDataGetSaveDataMemory2, sceSaveDataSetSaveDataMemory2]

- [sceSaveDataGetSaveDataMemory, sceSaveDataSetSaveDataMemory, sceSaveDataGetSaveDataMemory2, sceSaveDataSetSaveDataMemory2](../../../core/libs/prx/libSceSaveData.native/Export.cpp) (libSceSaveData.native) - whether retail console firmware returns SAVE_DATA_ERROR_PARAMETER for non-zero out-of-bounds offsets, negative offsets, null buffers, or unwritable destination buffers in save data memory operations remains unmeasured against console diagnostics. Non-zero requests with null buffers, negative offsets cast to unsigned sizes, offsets exceeding prepared memory size, or destination buffers that cannot be written return SAVE_DATA_ERROR_PARAMETER, while zero-length requests succeed without I/O.
