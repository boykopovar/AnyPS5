# libc

## add Functional

- [fputs](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - a null string faults, as the SDK 7.00 `libc.prx` does. A non-null string is copied through guest memory and an unreadable or unterminated pointer faults instead of reading host-side. The console's result for an inaccessible non-null `fputs` string is not measured. Closes when: measured on a PS5
