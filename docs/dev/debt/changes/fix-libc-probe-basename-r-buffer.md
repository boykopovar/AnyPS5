# libc

## add Unknown function info

- [basename_r buffer](../../../core/libs/prx/libc/src/StringExtensions.cpp) (libc) - checked guest reads stop at the terminator. `GuestWritable_nid_no_patch` validates the complete destination span, including watched pages, before `GuestCopyOut_nid_no_patch` prepares and writes the result. An unreadable path, host-side read failure, or a non-null unwritable buffer returns null with `errno` 14 (`EFAULT`) and leaves the buffer untouched. Console behavior for unmapped user pointers is unmeasured.
