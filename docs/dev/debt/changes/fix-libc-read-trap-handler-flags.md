# libc

## add Functional

- [Registers of a thread waiting in a read trap](../../../core/libs/prx/libc/src/GuestWriteWatch.cpp) (libc, Linux): on a thread with an alternate signal stack the read trap waits on the interrupted stack and copies the general registers and the lower 128 bits of the vector registers there. The upper halves of the AVX registers stay in the signal frame on the alternate stack, so code that scans the stack of a thread stopped during the wait does not find a value held only in them. Closes when the whole extended state is copied.
