# libSceNet

## add Functional

- [sceNetBind, sceNetListen and sceNetAccept on peer type 10](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - type 10 maps to a host TCP socket: bind uses `sin_port` and keeps `sin_vport` (bytes 8-9 of an IPv4 address) for `sceNetGetsockname`, listen treats type 10 as a stream listener (type 6 fails with `EOPNOTSUPP`), and accept returns a type 10 socket with the listener's local vport and its inherited non-blocking mode and timeouts; its address copy-out reports the host peer address with vport 0 because peer virtual-port routing and framing are not carried, as does `sceNetGetpeername` on the accepted socket. Accept on a non-listening peer socket fails with `EINVAL`; type 10 bind, listen and accept are not measured on a console.
