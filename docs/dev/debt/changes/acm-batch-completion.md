# libSceAcm

## add Unknown function info

- [ACM batch submission](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffers` consumes `batch_info[0]` in mode zero and accepts a null entry as an empty submission. Nonzero modes retain the host's descriptor-count validation without execution until their firmware semantics are known. Waiting on a batch ID not issued by the context throws. Submission returns `SCE_ACM_ERROR_BAD_POINTER` on inaccessible host storage.

## remove batches execute as silent no-ops

## add Functional

- [ACM batch execution](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - only FFT and inverse FFT jobs execute. Panner, reverb and other commands throw before any transform is executed. Priority records are accepted and have no scheduling effect for synchronous execution. Command streams larger than 64 MiB throw. Numeric precision and packing have not been independently measured on the console.
