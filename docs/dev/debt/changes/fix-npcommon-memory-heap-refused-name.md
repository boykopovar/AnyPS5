# libSceNpCommon

## add Functional

- [sceNpMemoryHeapInit](../../../core/libs/prx/libSceNpCommon/Runtime.cpp) (libSceNpCommon) - when the kernel refuses the name (32 bytes or more, NULL or unreadable), it returns the kernel error and releases the memory that `sceKernelMapNamedFlexibleMemory` keeps mapped in that case. Whether the console module releases or keeps it is not measured.
