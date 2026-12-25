# libkernel

## add Functional

- [getsockopt with a length of 2 GiB or more](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - an `EINVAL` before the descriptor and option checks, and success with a length of 0 for a null value, follow FreeBSD 11.4's [`kern_getsockopt`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/uipc_syscalls.c#L1495-L1498) and are not measured. On a PS5 (firmware 13.59) only known options (`SO_TYPE`, `IPV6_V6ONLY`) on valid sockets with a value were measured; they fail with `EINVAL` and leave the length and the value unchanged
