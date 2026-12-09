# libSceAcm

## add Unknown function info

- [ACM batch submission](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffers` consumes `batch_info[0]` in mode zero and accepts a null entry as an empty submission. Waiting on a batch ID not issued by the context throws. Submission returns `SCE_ACM_ERROR_BAD_POINTER` on inaccessible host storage.

## remove batches execute as silent no-ops

## add Silent stubs

- [ACM batch submission in nonzero modes](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffers` validates descriptors and returns a completed batch ID without executing them. The firmware semantics of these modes are unknown.

## add Functional

- [ACM batch execution](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffer` and mode-zero `sceAcmBatchStartBuffers` execute inverse FFT jobs and forward FFT jobs whose flags include 1 (real input). Forward FFT jobs without flag 1 (complex input), panner, reverb and other commands throw before any transform is executed. Priority records have no scheduling effect for synchronous execution. Readable command spans larger than 64 MiB throw. Numeric precision and packing have not been independently measured on the console.
