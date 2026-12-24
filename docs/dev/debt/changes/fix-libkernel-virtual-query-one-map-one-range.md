# libkernel

## add Unknown function info

- [sceKernelVirtualQuery ranges](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) (libkernel) - neighbouring direct maps with adjacent physical memory stay one range per map call, where [a PS4 merges them](https://github.com/ps4emulation/integration_tests/blob/2c4f767bcb/tests/code/memory_test/code/test_550.cpp#L110-L145) from SDK 5.50 on. Equal parts of one map call join again, as on [a PS4](https://github.com/ps4emulation/integration_tests/blob/2c4f767bcb/tests/code/memory_test/code/test_200.cpp#L118-L212). A memory pool commit is one range too, whatever was committed there before. None of this was measured on a PS5. Images and heap blocks stay split after a protection change is undone. When a record cannot be stored for lack of host memory, that memory is reported in its host pieces. Closes when: they are measured on a PS5
