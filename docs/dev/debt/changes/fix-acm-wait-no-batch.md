# libSceAcm

## add Unknown function info

- [sceAcmBatchWait without a batch](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - the batch ID `0xFFFFFFFF` returns 0 on a valid context. FMOD stores this value while it has no outstanding batch and passes it to the wait before its first batch start (PPSA02456); its mixer then starts the next batch whether the wait returned 0 or an error. The value the console returns is unmeasured. Every other batch ID not issued by the context throws. Closes when: measured on a PS5.
