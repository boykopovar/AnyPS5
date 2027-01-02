# libkernel

## change [kqueue and kevent]

- [kqueue and kevent](../../../core/libs/prx/libkernel/Equeue/src/Kqueue.cpp) `GuestSockets::Ready` on Linux now returns false for a never-connected TCP socket whose receive end has not been shut down, matching the `poll` code at line 2291 that skips these sockets. Without this, Linux's `POLLHUP` on a never-connected TCP socket caused `EVFILT_READ` and `EVFILT_WRITE` knotes to fire immediately with `EV_EOF`, while FreeBSD 11's `filt_soread` and `filt_sowrite` stay silent because the socket has no `SS_ISCONNECTED` state.
