# libc

## change [__std_max_8i]

- [__std_max_8i](../../../core/libs/prx/libc/src/VectorAlgorithms.cpp) (libc, NID `oLoo17ObE4A`) calls `GuestFault_nid_no_patch` for null, empty, reversed or partial-element ranges, on which the system `libSceLibcInternal` faults with SIGSEGV, measured as a payload process on a device (firmware 13.00): an empty range on a valid buffer, null bounds, a range reversed by one element and ranges ending inside an element. The nonempty-range signature, signed 64-bit value result and unaligned reads follow PPSA03671 v01.001.005's bundled `libc.prx` at RVA `0x63790`, size `0x1f4`, read from disassembly and run directly on the host.

## change [__std_min_4u]

- [__std_min_4u](../../../core/libs/prx/libc/src/VectorAlgorithms.cpp) (libc, NID `60rcqDrkUNY`) calls `GuestFault_nid_no_patch` for null, empty, reversed or partial-element ranges, on which the system `libSceLibcInternal` faults with SIGSEGV, measured as a payload process on a device (firmware 13.00): an empty range on a valid buffer, null bounds, a range reversed by one element and ranges ending inside an element. The nonempty-range signature, unsigned 32-bit value result and unaligned reads follow PPSA03671 v01.001.005's bundled `libc.prx` at RVA `0x62680`, size `0x1a2`, read from disassembly and run directly on the host.

## change [__std_min_8u]

- [__std_min_8u](../../../core/libs/prx/libc/src/VectorAlgorithms.cpp) (libc, NID `i8DeU1sI6I4`) calls `GuestFault_nid_no_patch` for null, empty, reversed or partial-element ranges, on which the system `libSceLibcInternal` faults with SIGSEGV, measured as a payload process on a device (firmware 13.00): an empty range on a valid buffer, null bounds, a range reversed by one element and ranges ending inside an element. The nonempty-range signature, unsigned 64-bit value result and unaligned reads follow PPSA03671 v01.001.005's bundled `libc.prx` at RVA `0x62a30`, size `0x2a4`, read from disassembly and run directly on the host.

## change [__std_max_4i]

- [__std_max_4i](../../../core/libs/prx/libc/src/VectorAlgorithms.cpp) (libc, NID `GE0yqFd83PA`) calls `GuestFault_nid_no_patch` for null, empty, reversed or partial-element ranges, on which the system `libSceLibcInternal` faults with SIGSEGV, measured as a payload process on a device (firmware 13.00): an empty range on a valid buffer, null bounds, a range reversed by one element and ranges ending inside an element. The nonempty-range signature, signed 32-bit value result and unaligned reads follow PPSA03671 v01.001.005's bundled `libc.prx` at RVA `0x63430`, size `0x1a2`, read from disassembly and run directly on the host.

## change [__std_max_8u]

- [__std_max_8u](../../../core/libs/prx/libc/src/VectorAlgorithms.cpp) (libc, NID `Lg0dYZuDrz4`) calls `GuestFault_nid_no_patch` for null, empty, reversed or partial-element ranges, on which the system `libSceLibcInternal` faults with SIGSEGV, measured as a payload process on a device (firmware 13.00): an empty range on a valid buffer, null bounds, a range reversed by one element and ranges ending inside an element. The nonempty-range ABI and unsigned 64-bit result follow the `libc.prx` bundled with PPSA03671, read from disassembly and compared on a Windows host without running its initializers.

## change [__std_min_8i]

- [__std_min_8i](../../../core/libs/prx/libc/src/VectorAlgorithms.cpp) (libc, NID `HWeZH0iNZU8`) calls `GuestFault_nid_no_patch` for null, empty, reversed or partial-element ranges, on which the system `libSceLibcInternal` faults with SIGSEGV, measured as a payload process on a device (firmware 13.00): an empty range on a valid buffer, null bounds, a range reversed by one element and ranges ending inside an element. The nonempty-range signature, signed 64-bit value result and unaligned reads follow PPSA03671 v01.001.005's bundled `libc.prx` at RVA `0x62830`, size `0x1f4`, read from disassembly and run directly on the host.

## change [__std_max_4u]

- [__std_max_4u](../../../core/libs/prx/libc/src/VectorAlgorithms.cpp) (libc, NID `fxmF53LHALE`) calls `GuestFault_nid_no_patch` for null, empty, reversed or partial-element ranges, on which the system `libSceLibcInternal` faults with SIGSEGV, measured as a payload process on a device (firmware 13.00): an empty range on a valid buffer, null bounds, a range reversed by one element and ranges ending inside an element. The nonempty-range signature, unsigned 32-bit value result and unaligned reads follow PPSA03671 v01.001.005's bundled `libc.prx` at RVA `0x635e0`, size `0x1a2`, read from disassembly and run directly on the host.

## change [__std_min_4i]

- [__std_min_4i](../../../core/libs/prx/libc/src/VectorAlgorithms.cpp) (libc, NID `lpMzqv5j5HY`) calls `GuestFault_nid_no_patch` for null, empty, reversed or partial-element ranges, on which the system `libSceLibcInternal` faults with SIGSEGV, measured as a payload process on a device (firmware 13.00): an empty range on a valid buffer, null bounds, a range reversed by one element and ranges ending inside an element. The nonempty-range signature, signed 32-bit value result and unaligned reads follow PPSA03671 v01.001.005's bundled `libc.prx` at RVA `0x624d0`, size `0x1a2`, read from disassembly and run directly on the host.
