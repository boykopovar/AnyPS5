# libc

## add Functional

- [std::__1::condition_variable address checks](../../../core/libs/prx/libc/src/LibcxxCondition.cpp) (libc) - the condition and the unique_lock mutex are checked for writability inside a GuestArena host-write scope, so a handle in shared guest memory whose pages are armed for write collection is accepted, as the store it guards would be. Before this, an armed page read as read-only and wait, timed wait, notify and destruction threw invalid_argument. Read-only and null handles are still refused. The Windows test arms a mapped section and checks every operation; armed GuestWriteWatch pages on macOS and Linux are not tested here.
