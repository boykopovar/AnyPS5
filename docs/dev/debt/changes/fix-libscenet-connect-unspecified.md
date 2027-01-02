# libkernel

## change [connect to the unspecified address]

- [connect to the unspecified address](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp) (libkernel) - `sendto` and `sendmsg` to `::` on an `AF_INET6` socket go to the host unchanged and fail with `EADDRNOTAVAIL` on Windows, where FreeBSD 11.4's `udp6_output` leaves `::` as it is. `connect` on an `AF_INET6` socket replaces `::` with `::1`, as FreeBSD 11.4's `in6_pcbladdr` does, also on Linux, whose `tcp_v6_connect` and `ip6_datagram_connect` would use `::ffff:127.0.0.1` for a socket bound to a v4-mapped address. On Windows, `INADDR_ANY` and `::ffff:0.0.0.0` destinations become `127.0.0.1`, where FreeBSD 11.4's `in_pcbconnect_setup` uses the first interface address (the jail's in a jail), so the peer can differ; Linux and macOS leave them to the host. None of this was measured on a console. [sceNetConnect and sceNetSendto](../../../core/libs/prx/libSceNet/Export.cpp) do the same
