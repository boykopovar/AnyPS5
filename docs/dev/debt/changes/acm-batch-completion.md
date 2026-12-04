# libSceAcm

## add Unknown function info

- [ACM batch submission](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffers` consumes `batch_info[0]` in mode zero. The other modes and the return code for waiting on a batch ID not issued by the context are unknown and throw. Submission returns `SCE_ACM_ERROR_BAD_POINTER` on inaccessible host storage.

## remove batches execute as silent no-ops

## add Functional

- [ACM batch execution](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - only FFT and inverse FFT jobs execute. Panner, reverb and other commands throw before any transform is executed. Priority records are accepted and have no scheduling effect for synchronous execution. Command streams larger than 64 MiB throw. Numeric precision and packing have not been independently measured on the console.
