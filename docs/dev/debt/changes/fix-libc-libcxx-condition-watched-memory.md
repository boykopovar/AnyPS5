# libc

## add Functional

- [std::__1::condition_variable address checks](../../../core/libs/prx/libc/src/LibcxxCondition.cpp) (libc) - the condition and the unique_lock mutex are checked for writability inside a GuestArena host-write scope, so a handle in an armed shared guest page is accepted, and read-only and null handles are refused. Armed GuestWriteWatch pages on macOS and Linux are not tested.
