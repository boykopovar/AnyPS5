# libSceAgcDriver

## add Functional

- [Immediates of COPY_DATA and DMA_DATA](../../../core/libs/prx/libSceAgcDriver/Execution/src/Pm4.cpp) (libSceAgcDriver) - a 64-bit `COPY_DATA` immediate stores both dwords, a 32-bit one only the low dword, and a `DMA_DATA` fill repeats the low dword and ignores the high one, as the packet writers of AMD's PAL describe the fields. What a console's GPU stores is not measured
