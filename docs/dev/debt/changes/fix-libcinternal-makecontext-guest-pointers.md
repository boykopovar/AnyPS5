# libSceLibcInternal

## change `lib/libc/amd64/gen/makecontext.c`

- [makecontext](../../../core/libs/prx/libSceLibcInternal/UserContext.cpp) (libSceLibcInternal) follows FreeBSD 11's `lib/libc/amd64/gen/makecontext.c`: at most six arguments, a stack of at least `MINSIGSTKSZ` (2048) bytes, and `exit(0)` when the function returns with no `uc_link`. The console's version is not verified; an unreadable context or an unwritable context or stack calls `GuestFault_nid_no_patch`, where FreeBSD would fault. The `Aps5MakecontextStart` (non-SEH) and `Aps5MakecontextFinish` helpers read the six start argument words and the `uc_link` field with `GuestCopyIn_nid_no_patch` and fault on a null, unreadable or truncated read; the Windows `__SEH__` start stub still reads the six words from the guest stack in assembly.
