# libSceAcm

## add Unknown function info

- [ACM batch submission](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffers` consumes `batch_info[0]` in mode zero and accepts a null entry as an empty submission. Nonzero modes retain the host's descriptor-count validation until their firmware semantics are known. Waiting on a batch ID not issued by the context throws. Submission returns `SCE_ACM_ERROR_BAD_POINTER` on inaccessible host storage. The existing job execution stub remains until encoded commands are implemented.
