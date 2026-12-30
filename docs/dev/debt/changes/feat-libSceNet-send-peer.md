# libSceNet

## add Functional

- [sceNetSend on peer sockets](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - type 6 and type 10 peer sockets have no virtual-port routing or peer framing: `sceNetSend` sends through the host UDP or TCP socket with the flags (`MSG_DONTWAIT` and `MSG_NOSIGNAL`, other flags `EOPNOTSUPP`), send timeout, error mapping and partial-progress behavior of other sockets; a console type 6 routes to a peer virtual port and type 10 runs over a P2P UDP transport. Peer send is not measured on a console.
