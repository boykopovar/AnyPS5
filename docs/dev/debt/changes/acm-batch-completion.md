# libSceAcm

## add Unknown function info

- [ACM batch submission](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffers` consumes `batch_info[0]` in mode zero and accepts a null entry as an empty submission. Waiting on a batch ID not issued by the context throws. Submission returns `SCE_ACM_ERROR_BAD_POINTER` on inaccessible host storage.

## remove batches execute as silent no-ops

## add Silent stubs

- [ACM batch submission in nonzero modes](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffers` validates descriptors and returns a completed batch ID without executing them. The firmware semantics of these modes are unknown.
- [ACM batch submission with unsupported commands](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffer` and mode-zero `sceAcmBatchStartBuffers` return a completed batch ID without executing when the batch contains panner, reverb, Audio3d or other unsupported commands, forward FFT jobs without flag 1 (complex input), or a command span larger than 64 MiB.

## add Functional

- [ACM batch execution](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffer` and mode-zero `sceAcmBatchStartBuffers` execute inverse FFT jobs and forward FFT jobs whose flags include 1 (real input). Priority records have no scheduling effect for synchronous execution. Numeric precision and packing have not been independently measured on the console.
