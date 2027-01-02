# libc

## add Functional

- [_Cnd_timedwait and _Mtx_timedlock deadlines](../../../core/libs/prx/libc/src/Threads.cpp) (libc) - read from the disassembly of the `libc.prx` that PPSA02681 ships (SHA-256 `3dc355d891cb7769acdb093ef6edea9fa1136f78ae3041e31d0a80c20394b09b`) and not run on a console: the time left until the deadline is passed to `scePthreadCondTimedwait` and `scePthreadMutexTimedlock` as the low 32 bits of a microsecond count, so a wait of 2^32 microseconds (about 71.6 minutes) or more ends after the remainder. The same happens here.
