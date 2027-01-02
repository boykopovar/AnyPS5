# libSceNet

## add Functional

- [sceNetSetsockopt and sceNetGetsockopt](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) at level `IPPROTO_IP` (0) - unmeasured through libSceNet on a console: they run libkernel's [`IPPROTO_IP` option code](../../../core/libs/prx/libkernel/Socket/src/SocketOptions.cpp) on state kept per libSceNet socket, so `IP_TTL`, `IP_TOS`, `IP_MULTICAST_IF`, `IP_MULTICAST_TTL`, `IP_MULTICAST_LOOP`, `IP_ADD_MEMBERSHIP`, `IP_DROP_MEMBERSHIP` and the `IP_RECV*` options behave as libkernel's `setsockopt` and `getsockopt` do after a payload process on a PS5 (firmware 13.60), with the gaps libkernel's entries for those options list. An accepted socket takes the listener's `IP_TTL` and `IP_TOS`, as libkernel's `accept` does. A null value still fails with `EINVAL`, as at the other levels here.
