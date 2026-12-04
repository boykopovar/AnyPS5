# libSceAcm

## add Unknown function info

- [ACM batch submission](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - `sceAcmBatchStartBuffers` consumes `batch_info[0]` in mode zero. The other modes and the return code for waiting on a batch ID not issued by the context are unknown and throw. Submission returns `SCE_ACM_ERROR_BAD_POINTER` on inaccessible host storage. The existing job execution stub remains until encoded commands are implemented.
