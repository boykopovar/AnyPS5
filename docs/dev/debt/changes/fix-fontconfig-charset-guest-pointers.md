# libfontconfig

## add Functional

- [FcCharSet handle validation](../../../core/libs/prx/libfontconfig/Export.cpp) (libfontconfig) - `FcCharSetCreate` tracks live host `FcCharSet` handles and `FcCharSetSubtractCount`, `FcCharSetMerge`, `FcCharSetDestroy`, and `FcCharSetAddChar` reject untracked or faulted guest pointers without dereferencing them while preserving `errno`; console behavior on faulted pointers is unverified.
