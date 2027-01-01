# libc

## add Functional

- [gmtime_s and localtime_s guest pointers](../../../core/libs/prx/libc/src/Time.cpp) (libc) read the timer with `GuestCopyIn_nid_no_patch` and write the result with `GuestCopyOut_nid_no_patch`, as `gmtime_r` and `localtime_r` do, so an unreadable timer or an unwritable result returns null with `errno` `EFAULT` (14) and leaves `errno` unchanged on success. `gmtime`, `localtime` and `ctime` pass their timer through the same copy: for an unreadable one `gmtime` and `localtime` return null with `EFAULT`, while `ctime` returns `??? ??? ?? ??:??:?? ????` and a newline with `EINVAL` (22), as it does for an unrepresentable time. This is a host-safety fallback: the console's result for an inaccessible pointer is not measured. Closes when: compared with the console.
