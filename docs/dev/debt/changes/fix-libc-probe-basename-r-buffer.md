# libc

## add Unknown function info

- [basename_r buffer](../../../core/libs/prx/libc/src/StringExtensions.cpp) (libc) - checked guest reads stop at the terminator. `GuestWritable_nid_no_patch` validates the complete destination span, including watched pages, before `GuestCopyOut_nid_no_patch` prepares and writes the result. Checked read or write failures return null with `errno` 14 (`EFAULT`). Input read failures and rejected destination spans leave the buffer untouched. Console behavior for unmapped user pointers is unmeasured.
