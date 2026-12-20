# libSceNet

## add Unknown function info

- [sceNetConfigSetIfFlags, sceNetConfigUnsetIfFlags, and sceNetConfigUpInterfaceWithFlags](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - non-loopback interfaces and flags beyond `NET_IFF_UP` (`0x1`) throw `NotImplemented_nid_no_patch` because non-loopback configuration and additional interface flags remain unmeasured on PS5 hardware. On `NET_IF_LO0` (`0`), toggling `NET_IFF_UP` in `g_lo0_flags` follows the existing `sceNetConfigDownInterface` / `sceNetConfigUpInterface` model (`78b227baa41`) derived from FreeBSD 11.4 `sys/net/if.c` (`SIOCSIFFLAGS`), leaving `IFF_LOOPBACK | IFF_RUNNING | IFF_MULTICAST` intact and without gating loopback traffic. Closes when: flag masks, error codes for read-only/unsupported flags, traffic gating, and non-loopback configuration are measured on a PS5.
