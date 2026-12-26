# libSceAgc

## change [sceAgcDcbWaitRegMem, sceAgcAcbWaitRegMem]

- [sceAgcDcbWaitRegMem, sceAgcAcbWaitRegMem](../../../core/libs/prx/libSceAgc/Command/src/Memory.cpp) (libSceAgc) - follow prosper's console measurements (`agcbuild_AcbWaitRegMem_a/b/c` and `agcbuild_DcbWaitRegMem_a/b/c`) and a PS5 payload process (firmware 14.40; a title process may differ): the address in the wait packet loses its low two bits (three for a 64-bit wait) while the 0x342 wrapper keeps them, the cache policy keeps its low two bits, the poll interval stops at 0xffff, compare function 7 is written, and a size of 0x11 or 0x22 returns null and writes nothing. Not measured: a compare function above 7 with a valid size, an operation outside its field and an address above 48 bits, which still throw; and what the GPU does with compare function 7, which the driver refuses when the wait is submitted.

## add Unknown function info

- [sceAgcDcbWriteData, sceAgcAcbWriteData](../../../core/libs/prx/libSceAgc/Command/src/Memory.cpp) (libSceAgc) - a PS5 payload process (firmware 14.40; a title process may differ) keeps 5 bits of the destination (4 in the compute form), 2 of the cache policy and 1 of the increment and of the write confirm, clears the low 2 address bits in the draw form only, and drops the write confirm for destination 0, as written here. Not measured: destination 1 of the draw form with a write confirm, which is written; a destination above its field that becomes 0, whose write confirm is dropped too; and a null payload or a count of 0 or above 0x3ffd, which throw.
