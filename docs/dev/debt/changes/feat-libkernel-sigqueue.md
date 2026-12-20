# libkernel

## add Functional

- [sigqueue](../../../core/libs/prx/libkernel/System/src/Signals.cpp) (libkernel, libkernel_sys) follows FreeBSD 11.4's `kern_sigqueue`, with limits. The signal is raised in the calling thread, as `kill` does here, not offered to other threads of the process. `si_uid` is left 0, as for `kill`. The limit of 128 pending signals (`EAGAIN`) counts the queued entries only when `sigqueue` itself queues one. A signal without a host equivalent whose disposition is the default action fails with `EINVAL`, as `raise` does
