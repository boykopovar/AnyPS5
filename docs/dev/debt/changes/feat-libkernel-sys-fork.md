# libkernel_sys

## change [fork]

- [fork](../../../core/libs/prx/libkernel_sys/Export.cpp) (libkernel_sys) creates a child with host `fork` on Linux and macOS; Windows throws through `NotImplemented_nid_no_patch`. The child runs the guest `pthread_atfork` child handlers and returns 0; the parent runs parent handlers and returns the child's host PID, which is its guest PID. `errno` is preserved as FreeBSD 11.4's `__thr_fork` does and host fork errors translate to guest errno. PPSA19111 calls it in `Posix_Daemonize` with `-daemonize` and before `execvp("xdg-open")` in `Platform_ShellExecute`. [setsid](../../../core/libs/prx/libkernel_sys/Export.cpp) fails with `EPERM`, as FreeBSD's does for a process group leader, since the guest is taken to lead its own process group (see `kill`). [umask](../../../core/libs/prx/libkernel_sys/Export.cpp) keeps the guest's mask (initially 022, masked to 07777) and returns the previous one, Linux named shared-memory creation applies it, but ordinary files use the host process's mask

## add Functional

- [fork child state](../../../core/libs/prx/libkernel_sys/Export.cpp) (libkernel_sys) - locks the guest thread, signal and timer state and the libc heap, arena, environment and path state around the host fork, resets them in the child, keeps only the calling guest thread and clears pending signals, interval timers, kernel timers and the wake relay. Console behaviour of this child state is unmeasured. Other libc and libkernel state (file descriptor and archive tables, write watch, guest allocation registry, locale and loaded modules) is not bracketed, so a fork while another thread holds its lock can deadlock. `vfork` still throws

# libkernel

## change [pthread_atfork]

- [pthread_atfork](../../../core/libs/prx/libkernel/Pthread/Posix/Atfork.cpp) (libkernel) appends the three handlers to a process-wide list and returns 0, or `ENOMEM` when the entry cannot be allocated, as FreeBSD 11.4's [`_pthread_atfork`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libthr/thread/thr_fork.c#L78-L100) does; null handlers are accepted. `fork` in libkernel_sys runs prepare handlers in reverse registration order before the host fork and parent or child handlers in registration order afterwards; `vfork` is absent. Handlers of a module that is unloaded stay in the list, where FreeBSD's `__pthread_cxa_finalize` removes them. PPSA97358 has a source-level call from the constructor `rcu_init` ([rcu.c](https://github.com/ZiZc3/XPSemu/blob/8eec07b4e31f66dce8e0b05c1ca1281af303e933/util/rcu.c#L488-L495)), but current-main runtime reachability is unverified
