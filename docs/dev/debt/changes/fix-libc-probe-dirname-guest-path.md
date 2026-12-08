# libc

## add Unknown function info

- [dirname guest path](../../../core/libs/prx/libc/src/StringExtensions.cpp) (libc) - the path is read with checked guest copies; an unreadable path or host-side read failure returns null with `errno` 14 (`EFAULT`) and leaves the thread-local result untouched. This is a host-safety fallback; the console module reads user memory directly, and whether it faults on an unmapped path is unmeasured.
