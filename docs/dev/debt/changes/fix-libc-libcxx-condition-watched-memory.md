# libc

## add Functional

- [std::__1::condition_variable address checks](../../../core/libs/prx/libc/src/LibcxxCondition.cpp) (libc) - a condition or unique_lock mutex in a GuestWriteWatch page armed on macOS or Linux is untested. The writability check runs inside a GuestArena host-write scope, which reopens armed shared views on Windows.
