# shader

## add Functional

- [Storage buffer ranges of 2 GiB or more](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (shader recompiler) - NVIDIA's Windows driver 621.47 (RTX 3060) returns 0 from `OpArrayLength` for a storage buffer range of 0x80000000 bytes or more. Where `robustStorageBufferAccessSizeAlignment` is 1, a length of 0 is read as the most elements a 32-bit byte offset addresses, so the V# bound and robust buffer access decide; over the end of such a range an unaligned store, or a 64-bit atomic done as two dwords, then changes its first dword only. With `APS5_NO_EXACT_ROBUST_LOADS`, or another alignment and a length of 0, such a view still drops guarded stores and atomics. Masked accesses use element 0xffffffff: 0xfffffffe wraps to byte 0xfffffff8 there, inside the largest range. [BufferLargeView](../../../core/libs/prx/libSceAgcDriver/tests/execution/BufferLargeView.cpp) covers 2 GiB. Closes when: `OpArrayLength` is right for these ranges on every supported driver.

# libSceAgcDriver

## change [PM4 type-0 packets]

- [PM4 type-0 packets](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Packets/CommandValidation.cpp) (libSceAgcDriver) - a dword of packet type 0, a zero header included, is rejected with `unsupported PM4 packet type` and the submission throws. The console's handling of such dwords is unverified: shadPS4 (`liverpool.cpp`) stops on type 0, KytyPS5 (`graphicsRun.cpp`) reads no type bits and stops on a zero header as an unknown op, fpPS4 (PS4, `onPm40`) skips header plus count + 1 dwords, applying no register writes. The zero headers PPSA15246 was rejected for (from dword 15 of 6369 or 6387) were gaps around REWIND packets that its compute shader fills with packets through a V# of stride 1 and 0xffffffff records; the host NVIDIA driver dropped those stores (Storage buffer ranges of 2 GiB or more in [shader.md](shader.md)).
