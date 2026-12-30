# libSceNet

## change [sceNetResolverConnectCreate, Connect, Destroy, Abort]

- [sceNetResolverConnectCreate, Connect, Destroy, Abort](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - implemented with host-side `ResolverConnectionState` tracking and `getaddrinfo` resolution (IPv6 then IPv4) over `sceNetSocket`/`sceNetConnect`. `sceNetResolverConnect` applies positive `connectionTimeout` via `NET_SO_SCE_CONNECTTIMEO`, while `resolverTimeout` and `resolverRetryCount` are not yet applied, and the internal `0x1E0`-byte struct only tracks the created bit at `0x1D8`. Checking writability before copying and holding `g_resolverConnMutex` across created-bit access and registry updates are host-safety and concurrency invariants; unmeasured on a console.
