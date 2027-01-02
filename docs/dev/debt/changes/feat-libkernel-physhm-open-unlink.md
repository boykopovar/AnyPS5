# libkernel

## change [physhm_open, physhm_unlink]

- [physhm_open, physhm_unlink](../../../core/libs/prx/libkernel/File/src/SharedMemory.cpp) (libkernel, NIDs `n371J5cP+uo` and `AUqJNkobQ1c`) - 13.60 syscalls 629/630 (0x2320/0x2340). `physhm_open(path,flags,mode,type)` (0xffffffff9ed0c640): path 1 anonymous, else <=1024 leading `/`; flags bit 0 or outside 0x200e02 EINVAL (0xffffffff9ed0bcc2..bcd8); anonymous O_RDWR; create (0xffffffff9ed0bca0/0xffffffff9ed0c170) type <21 except 10 (0xffffffff9e7b33e0/0xffffffff9ed0c1ae), existing O_CREAT|O_EXCL EEXIST, O_TRUNC EOPNOTSUPP (0xffffffff9ed0be5b..be7f), fd cloexec. `physhm_unlink` (0xffffffff9ed0cc70/0xffffffff9ed0c740) ENOENT absent; own namespace. fileops 0xffffffffa0941e30: read/write EOPNOTSUPP, lseek ESPIPE, ioctl only 0x4004a200 (0xffffffff9ed0d3c0; 1 anonymous 0xffffffff9ed0c041, 0 named 0xffffffff9ed0bf3f), fstat 0x9000|perm (0xffffffff9ed0d46c), ftruncate EOPNOTSUPP/ENOMEM (0xffffffff9ed0baf6). Type/auth-ID/0x200000 unmodeled; poll/kqfilter/chown use shm answers. Unmeasured on PS5

## add Functional

- [Inherited physhm descriptors](../../../core/libs/prx/libkernel/File/src/SharedMemory.cpp) (libkernel) - on Linux and macOS, a physical descriptor inherited across exec is found by one scan of the open descriptors at libkernel load, so it keeps physical file operations without a physhm_open call. On Windows, physical handles are created non-inheritable; a physical descriptor redirected into a child's standard stream loses its physical behavior because the descriptor table is process-local and an inherited anonymous physical object cannot be distinguished from a named one by its handle or name. Console behavior is unmeasured.
