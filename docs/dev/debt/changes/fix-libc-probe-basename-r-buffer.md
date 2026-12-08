# libc

## add Unknown function info

- [basename_r buffer](../../../core/libs/prx/libc/src/StringExtensions.cpp) (libc) - the path is read with checked guest copies and the complete destination span is checked with `GuestWritable_nid_no_patch` before the last path component is written with `GuestCopyOut_nid_no_patch`; an unreadable path, host-side read failure, or a non-null unwritable buffer makes the call return null with `errno` 14 (`EFAULT`), the same error channel as its `ENAMETOOLONG` result, and leaves the buffer untouched. This is a host-safety fallback; the console module reads and writes in user space, and whether it faults on unmapped memory is unmeasured.
