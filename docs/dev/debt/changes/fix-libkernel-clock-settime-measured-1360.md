# libkernel

## change [clock_settime]

- [clock_settime](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel) - a PS5 Pro payload process (firmware 13.60) accepted ids 16 and 17 without moving realtime; which clock they hold is unknown, here they change nothing. A null time pointer fails with `EINVAL`, an unreadable one with `EFAULT`; nanoseconds outside 0 to 999999999 or a negative second fail with `EINVAL`, seconds have no upper bound (`INT64_MAX` was accepted); every other clock id answers `EINVAL`. A valid `CLOCK_REALTIME` set answers `EPERM` and leaves the host wall clock alone: the console accepted it and moved realtime, but a title must not move the host clock. The jail model of #11216 does not hold; a title process was not measured.

## change [settimeofday]

- [settimeofday](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel_sys) - a PS5 Pro payload process (firmware 13.60) accepted null arguments and set the wall clock with a valid time, so the jail model of #11216 does not hold. It copies in the time (`EFAULT` for an unreadable pointer) and rejects microseconds outside 0 to 999999 or negative seconds with `EINVAL`; a valid time answers `EPERM` and leaves the host wall clock alone: the console accepted it and moved realtime, but a title must not move the host clock. A non-null timezone was not measured on a console: it still copies in and fails with `EPERM`, storing nothing, and `gettimeofday` reports 0 and 0. A title process was not measured.
