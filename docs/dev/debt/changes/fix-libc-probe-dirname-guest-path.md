# libc

## add Unknown function info

- [dirname guest path](../../../core/libs/prx/libc/src/StringExtensions.cpp) (libc) - checked guest reads stop at the terminator. An unreadable path or host-side read failure returns null with `errno` 14 (`EFAULT`) and leaves the thread-local result untouched. Console behavior for unmapped user pointers is unmeasured.
