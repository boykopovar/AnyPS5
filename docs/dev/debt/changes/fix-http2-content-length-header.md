# libSceHttp2

## add Functional

- [Content-Length request header](../../../core/libs/prx/libSceHttp2/Transport.cpp) (libSceHttp2) - a `Content-Length` header set with `sceHttp2AddRequestHeader` declares the body length as `sceHttp2SetRequestContentLength` does, in both header modes, so one field is sent and the last declaration wins; a value that is not a decimal 64-bit number throws. As with that setter, a length set on a template is replaced by the argument of `sceHttp2CreateRequestWithURL`. `sceHttp2RemoveRequestHeader` does not find it and returns `0x817B1025`. The console's handling of this header, of a value that differs from the declared length and of an invalid value is unmeasured.
