# libSceGnmDriver

## add Unknown function info

- [sceGnmDispatchInitDefaultHardwareState](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver, PS4) - a buffer below 256 dwords still returns 0 unwritten. A null or unwritable buffer of 256 dwords or more returns `0xffffffff` and is not written; the console's answer for those pointers is unmeasured. The packets themselves are not compared with console output.
