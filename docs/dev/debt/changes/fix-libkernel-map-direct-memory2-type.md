# libkernel

## change [sceKernelMapDirectMemory2 type]

- [sceKernelMapDirectMemory2 type](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - the mapped direct memory takes `type`, keeps it after the unmap, and keeps its own type for -1, as [a PS4](https://github.com/ps4emulation/integration_tests/blob/2c4f767bcb/tests/code/memory_test/code/test_100.cpp#L2325-L2362) (firmware 12.02) does; there and here types below -1 are `EINVAL`. Firmware 13.42's `libkernel.sprx` (`sceKernelMapDirectMemory2` at `0x19df0`) passes it to the map system call unchecked (`0x19e9a`); the result was not measured on a PS5. The PS4 also refuses types above 10, which a PS5 uses, and type 10 with a CPU or GPU write protection (`EACCES`); neither is refused here. Two checks before it are not reproduced: values in the module's zero-initialized writable data at `0x75378` (below 2) and `0x7562c` (bit 1) return `0x8002002d`. Read from disassembly, not measured on a console.
