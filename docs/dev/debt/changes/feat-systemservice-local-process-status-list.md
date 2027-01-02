# libSceSystemService

## add Unknown function info

- [sceLncUtilGetLocalProcessStatusList, sceSystemServiceGetLocalProcessStatusList](../../../core/libs/prx/libSceSystemService/Export.cpp) (libSceSystemService) - the console's count for a title with no local process, and its answer for capacity 0, are not measured: a payload process on firmware 14.42 got 0x80aa000c from the service for capacities 0 to 16. Here both write a count of 0 and touch no entry, since AnyPS5 runs one process and `sceSystemServiceAddLocalProcess` throws. A null list or count, or a capacity above 16, returns 0x80940005 and writes nothing, as that console did. The 0x80940001 before `sceLncUtilInitialize` follows the other LncUtil lists and is not measured. An unwritable count returns 0x80940005 as a host-safety fallback
