# libkernel

## add Unknown function info

- [sceKernelVirtualQuery ranges](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) (libkernel) - neighbouring direct maps with adjacent physical memory stay one range per map call, where [a PS4 merges them](https://github.com/ps4emulation/integration_tests/blob/2c4f767bcb/tests/code/memory_test/code/test_550.cpp#L110-L145) from SDK 5.50 on; a PS5 was not measured. Images and heap blocks stay split after a protection change is undone. When recording a map runs out of host memory, the map stays without a record and is reported in its host pieces. One map call is one range, and equal parts of it join again: the first is measured on [a PS5](https://gist.github.com/810385b1955e6c721b8d7eda2d629791) (firmware 13.60) for a new flexible map, the rest only on [a PS4](https://github.com/ps4emulation/integration_tests/blob/2c4f767bcb/tests/code/memory_test/code/test_200.cpp#L118-L212). Closes when: both are measured on a PS5
