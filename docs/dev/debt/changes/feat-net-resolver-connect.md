## change [sceNetResolverConnectCreate, Connect, Destroy, Abort]

- [sceNetResolverConnectCreate, Connect, Destroy, Abort](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - implemented with host-side `ResolverConnectionState` tracking and `getaddrinfo` resolution (IPv6 then IPv4) over `sceNetSocket`/`sceNetConnect`. `sceNetResolverConnect` validates `option` if non-null, but `resolverTimeout` and `resolverRetryCount` are not yet applied to non-blocking connect polling, and the internal `0x1E0`-byte struct only tracks the created bit at `0x1D8`. Not measured on a console.
