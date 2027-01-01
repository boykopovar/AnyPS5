# libSceHttp2

## add Functional

- [libSceHttp2 unsupported URL schemes](../../../core/libs/prx/libSceHttp2/Transport.cpp) (libSceHttp2) - sending a request whose URL does not start with `http://` or `https://` fails with `0x817B1061`, returned by `sceHttp2SendRequest` and queued as the completion of `sceHttp2SendRequestAsync`. The value is the one `sceHttp2WebSocketCreateRequest` returns for a scheme it does not support; the console's result for these requests, and whether `sceHttp2CreateRequestWithURL` already refuses the URL, are unmeasured.
