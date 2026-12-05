# libSceNet

## add Functional

- [sceNetSocketAbort](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - the PS5 receive error and socket abort flag semantics are unverified. Outside Windows, `sceNetRecv` and `sceNetRecvfrom` use the observed Windows errors (`EPIPE` once locally bound, `EINVAL` otherwise). An abort observed after the native read takes precedence even if that read received data; the PS5 ordering is unknown. `sceNetRecvmsg` still uses the native result. Flags are ignored on all hosts; on macOS, the connect-and-shutdown wakeup prevents reuse of an unconnected datagram socket after abort.
