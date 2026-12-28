# libc

## add Functional

- [Zeroed _Mtx and _Cnd handles](../../../core/libs/prx/libc/src/Threads.cpp) (libc) - read from the disassembly of the `libc.prx` that PPSA02681 ships (SHA-256 `3dc355d891cb7769acdb093ef6edea9fa1136f78ae3041e31d0a80c20394b09b`) and not run on a console, except for `_Mtx_trylock` and `_Mtx_timedlock` (measured): `_Mtx_lock`, `_Cnd_wait`, `_Cnd_timedwait`, `_Cnd_signal` and `_Cnd_broadcast` pass the handle's address straight to the `scePthread` calls, which create a mutex or condition in a slot that holds zero. The same happens here, also in `_Mtx_unlock`. Handles that were destroyed or never held one of these objects still throw as a debug guard.
