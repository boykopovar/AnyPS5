# libSceAcm

## add Functional

- [ACM batch input validation](../../../core/libs/prx/libSceAcm/Export.cpp) checks the raw command mapping in `sceAcmBatchStartBuffer` and the descriptors and used command mappings in `sceAcmBatchStartBuffers` before publishing a batch ID. An unreadable input or an offset beyond its capacity returns `SCE_ACM_ERROR_BAD_POINTER` as a host-side fallback. Firmware 13.42's [userspace wrapper](https://github.com/boykopovar/AnyPS5/pull/14975#issuecomment-6673188327) forwards descriptors to the driver; its errors for these inputs remain unmeasured. DSP execution, data referenced by the commands and completion still require separate work.
