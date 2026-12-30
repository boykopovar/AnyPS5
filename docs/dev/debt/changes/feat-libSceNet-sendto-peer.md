# libSceNet

## add Functional

- [sceNetSendto on peer sockets](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - type 6 and type 10 peer sockets use the host UDP or TCP socket and the shared `sceNetSendto` path: `MSG_DONTWAIT` and `MSG_NOSIGNAL` are accepted, other flags fail with `EOPNOTSUPP`, and buffer, length, address and destination validation, send timeout, error mapping and partial progress behave as for other sockets. Type 6 sends to `sin_addr:sin_port` and ignores `sin_vport`; an unconnected stream with an address reaches host `sendto` instead of FreeBSD 11.4's implied connect, leaving the host result. Peer sendto is not measured on a console.
