# libSceNet

## add Functional

- [sceNetSocketAbort](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - the PS5 receive error and socket abort flag semantics are unverified. Outside Windows, `sceNetRecv` and `sceNetRecvfrom` use the observed Windows errors (`EPIPE` once locally bound, `EINVAL` otherwise). Flags are ignored on all hosts; on macOS, the connect-and-shutdown wakeup prevents reuse of an unconnected datagram socket after abort.
