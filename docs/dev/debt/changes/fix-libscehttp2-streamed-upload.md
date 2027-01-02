# libSceHttp2

## add Functional

- [sceHttp2SendRequest body in pieces](../../../core/libs/prx/libSceHttp2/Transport.cpp) (libSceHttp2) - with a declared length, calls carrying less than the remaining bytes copy them and return 0; the request connects and sends once the declared length is collected, so connect and send errors and timeouts appear on the last call. Bytes past the declared length throw. The pattern (an empty or partial first call, then the rest) comes from titles; the console's return values for the partial calls are unmeasured. With `APS5_NET_DISCONNECTED` the first call fails as before.
