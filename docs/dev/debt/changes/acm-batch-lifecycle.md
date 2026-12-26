# libSceAcm

## add Unknown function info

- [ACM batch initialize, start and process](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - the arguments of `sceAcmBatchInitialize`, `sceAcmBatchInitializeLite`, `sceAcmBatchStart` and `sceAcmBatchProcess` and their meaning are unverified. Both initialize calls store the buffer, its size and offset 0 in the batch info. `sceAcmBatchStart` and `sceAcmBatchProcess` submit one batch through the path `sceAcmBatchStartBuffer` uses, with its limits; `sceAcmBatchProcess` returns no batch ID. Both refuse a non-null batch error pointer with `SCE_ACM_ERROR_BAD_POINTER`.

## add Silent stubs

- [ACM batch submission of multiple batches](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - the arguments of `sceAcmBatchStartMultiple` and their meaning are unverified. It checks that each of the `count` descriptors and its written commands are readable, then returns a completed batch ID without running any batch. A count of 0 returns a completed batch ID without reading the descriptor array. A null array or batch ID pointer, or a non-null batch error pointer, returns `SCE_ACM_ERROR_BAD_POINTER`.
