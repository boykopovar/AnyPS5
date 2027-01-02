# libc

## add Functional

- [Zeroed, destroyed and locked _Mtx and _Cnd handles](../../../core/libs/prx/libc/src/Threads.cpp) (libc) - read from the disassembly of the `libc.prx` that PPSA02681 ships (SHA-256 `3dc355d891cb7769acdb093ef6edea9fa1136f78ae3041e31d0a80c20394b09b`) and not run on a console, except for `_Mtx_trylock` and `_Mtx_timedlock` (measured): the calls pass the handle's address straight to the `scePthread` calls. A slot that holds zero gets a mutex or condition. A destroyed one makes `_Mtx_lock` and `_Cnd_timedwait` return 4, and `_Mtx_unlock`, `_Cnd_wait`, `_Cnd_signal` and `_Cnd_broadcast` return 0 without an effect. `_Mtx_destroy` leaves a locked mutex as it is; the error code that it returns there is not returned here. A handle that never held one of these objects still throws as a debug guard.
