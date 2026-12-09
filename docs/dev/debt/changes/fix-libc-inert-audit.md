# libc

## add Functional

- [_Atomic_is_lock_free_1, _2, _4, _8 and _Atomic_signal_fence](../../../core/libs/prx/libc/src/DinkumwareAtomics.cpp) (libSceLibcInternal, implemented in libc) are correct as constants: in PS5 firmware 13.60's `libSceLibcInternal.sprx` the four queries are `mov eax,1; ret` (0x8E8B0, 0x8E8C0, 0x8E8D0 and 0x8E8E0) and the fence is a lone `ret` (0x8F5A0). Dinkumware [VC12 xatomic.h](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xatomic.h#L2439-L2544) answers whether the size is at most `_ATOMIC_MAXBYTES_LOCK_FREE`, 8 bytes or more on x86-64, and makes the signal fence a compiler barrier only, which a call into another module already is. `guest_dinkumware_atomics` pins the four answers.

## change [std::error_category deleting destructor]

- [std::error_category deleting destructor](../../../core/libs/prx/libc/src/exception/StandardExceptions.cpp) (libc, NID `6CcKkO-b8-0`) - one title's bundled `libc.prx` and PS5 firmware 13.60's `libSceLibcInternal.sprx` (0x1B700) trap with `ud2`; this calls `GuestFault_nid_no_patch` instead. No title reaches it: `error_category` is abstract, so no complete object of it exists, each derived category has its own deleting destructor, and [Clang](https://github.com/llvm/llvm-project/blob/8c28b1a63e5c8e63a18457b5c112d72b96162011/clang/lib/CodeGen/CGClass.cpp#L1423-L1431) emits it as a trap for that reason. The complete-object (`ft5HxbN0c1o`) and base-object (`g8Jw7V6mn8k`) destructors are one `ret` (0x1B6F0 in 13.60) there and do nothing here too

## change [fgetln]

- [fgetln](../../../core/libs/prx/libc/src/StandardStreams.cpp) (libSceLibcInternal, implemented in libc) calls `GuestFault_nid_no_patch` for every input: in the console's `libSceLibcInternal.sprx` (an SDK 4.5x build bundled with a title, and PS5 firmware 13.60, both at 0x5FE80) the export is a `hlt` instruction, which faults in user mode and ends the process. FreeBSD's [fgetln](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/stdio/fgetln.c#L84-L85) is not implemented: a title that calls it ends on the console, so none that runs there does. Closes when: a firmware's export is read with a body other than `hlt`

## change [_sceLibcGetMallocParam]

- [_sceLibcGetMallocParam](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) answers null, which is the whole body of the export at `0xf9c0` in one title's bundled `libc.prx` and at 0x12B10 in PS5 firmware 13.60's `libSceLibcInternal.sprx` (`xor %eax,%eax; ret`). No argument is read, so the prototype is declared without parameters and any register a caller fills is ignored. It is documented as a null parameter block rather than a zero-sized one because the name and the neighbouring allocator exports both treat the result as a pointer. Unverified: no console run confirmed a caller.
