# libSceHttp

## change [libSceHttp](

- [libSceHttp](../../../core/libs/prx/libSceHttp/Export.cpp) - no request reaches the network, so `sceHttpsGetSslError` reports error 0 with detail 0; `sceHttpsGetCaList` and `sceHttpsFreeCaList` report an empty CA list (`certs` null, `certsNum` 0) and return 0, as no CA store is kept, and a null list returns `ERROR_INVALID_VALUE`; unlike shadPS4 they do not check that `http_ctx_id` is a live context nor that the library is initialised, and `sceHttpsFreeCaList` also nulls `certs`, which shadPS4 leaves untouched. The signatures and the `{ void* certs; int certsNum; }` layout follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/main/src/core/libraries/network/http.h) (PS4), not confirmed on a PS5 title

## remove [sceHttpSetSendTimeOut, sceHttpSetRecvTimeOut, sceHttpSetRequestContentLength]

## remove [sceHttpRemoveRequestHeader, sceHttpSetResolveRetry, sceHttpSetChunkedTransferEnabled, sceHttpsSetMinSslVersion]

## remove [sceHttpsEnableOption, sceHttpsDisableOption]

## remove [sceHttpAbortRequest](

## remove [sceHttpSetResponseHeaderMaxSize, sceHttpRedirectCacheFlush, sceHttpsUnloadCert]

## change [sceHttpSetRedirectCallback, sceHttpSetCookieRecvCallback, sceHttpsSetSslVersion, sceHttpsGetSslError]

- [sceHttpsGetSslError signature](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - follows [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/main/src/core/libraries/network/http.cpp) (PS4), which only logs and returns 0; a null `errNum` or `detail` is assumed to return `SCE_HTTP_ERROR_INVALID_VALUE` like `sceHttpGetLastErrno`

## remove [sceHttpSetAuthInfoCallback](

## change [sceHttpDbgEnableProfile](

- [sceHttpDbgEnableProfile](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - correct as it is: in the 13.60 module (see The 13.60 libSceHttp module below) the body at `0xc190` is a single `ret`, so it reads no argument and sets no result; the 0 returned here is one value of that unset register.

## change [sceHttpDbgSetPrintf](

- [sceHttpDbgSetPrintf](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - correct as `return 0`: in the 13.60 module the body at `0xc1b0` is `xor eax, eax; ret`, so it reads no argument and keeps no callback.

## remove [sceHttpSetConnectTimeOut](

## remove [sceHttpSetResolveTimeOut](

## remove [sceHttpAddRequestHeader](

## remove [sceHttpsSetSslCallback](

## add Silent stubs

- [Request settings without a sent request](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - `sceHttpSetConnectTimeOut`, `sceHttpSetSendTimeOut`, `sceHttpSetRecvTimeOut`, `sceHttpSetResolveTimeOut`, `sceHttpSetResolveRetry`, `sceHttpSetRecvBlockSize`, `sceHttpSetResponseHeaderMaxSize`, `sceHttpSetChunkedTransferEnabled`, `sceHttpSetRequestContentLength` and `sceHttpAddQuery` make the 13.60 module's checks (see Option setter checks below) and return 0, but keep nothing: the module stores each value on the template, connection or request, and only sending a request reads it. Closes when: `sceHttpSendRequest` sends requests.
- [Callbacks without a sent request](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - `sceHttpSetRedirectCallback`, `sceHttpSetCookieRecvCallback`, `sceHttpSetCookieSendCallback`, `sceHttpSetAuthInfoCallback` and `sceHttpsSetSslCallback` make the 13.60 module's checks and return 0 without keeping the callback or its argument, which the module stores and calls only while a request is sent. Closes when: `sceHttpSendRequest` sends requests.
- [TLS settings without a connection](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - `sceHttpsEnableOption`, `sceHttpsDisableOption`, `sceHttpsSetSslVersion` and `sceHttpsSetMinSslVersion` make the 13.60 module's checks (see TLS setting checks below) and return 0 without keeping the flags or the version, which only a TLS connection reads. For the verification flags `0x25`, `sceHttpsDisableOption` in the module also reads the process's authinfo and a registry setting before the id and may answer `0x8043506B`; that check is not made here, so a live object answers 0. Closes when: `sceHttpSendRequest` sends requests.
- [sceHttpSendRequest](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - makes the 13.60 module's checks (`0x11a30`: `BEFORE_INIT` with no live context, `INVALID_ID` for an id that is not a live request), then answers `SCE_HTTP_ERROR_NETWORK` (`0x80431063`) without sending anything and without calling the status callback. Past the checks the module starts the request (status callback, name resolution, connection, TLS) and answers with the network's result; here every send fails as it would on a console whose network request fails. Several titles import it. Closes when: requests are sent through libSceNet.
- [sceHttpsLoadCert and sceHttpsUnloadCert](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - make the 13.60 module's checks (`0x15ab0`, `0x15c00`: `BEFORE_INIT` with no live context, `INVALID_ID` for an id that is not a live context) and return 0 without loading or unloading anything. Past them the module calls `sceSslLoadCert` or `sceSslUnloadCert` on the SSL context id given to `sceHttpInit` and returns that answer; libSceSsl implements both, but libSceHttp does not link libSceSsl, and the patched-module test of libSceAvPlayer stages libSceHttp without it. No certificate is read, as no request is sent. Closes when: libSceHttp calls libSceSsl.

## add Functional

- [The 13.60 libSceHttp module](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - the decisions that cite it come from own disassembly of firmware 13.60 `system/common/lib/libSceHttp.sprx`, 305,328 bytes, SHA-256 `afb04af7a1076a0da45fe8763f01b869588bc29c35ae6a20c4d398dd113d97c3`, with each export found by its NID in the dynamic symbol table; the addresses given are entry points. Its exports test the library's init flag (`0x46824`, else `BEFORE_INIT`), and most then refuse a call with less than `0x3FD0` bytes of stack left (`0x80431076`, titles built with SDK 1.00 or later), which is not checked here. An id carries its object's kind in its top four bits (template 1, connection 2, request 3), which `HttpObjectKind` stands for here. No bytes of the module are in the repository; not measured on a console.
- [sceHttpGetStatusCode, sceHttpGetResponseContentLength, sceHttpGetAllResponseHeaders and sceHttpReadData](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - answer `SCE_HTTP_ERROR_BEFORE_SEND` (`0x80431065`) for a live request and write nothing, which is what the 13.60 module (`0x11ea0`, `0x11cb0`, `0x12510`, `0x11b70`) returns for a request that was never sent; no request is sent here, as `sceHttpSendRequest` answers `SCE_HTTP_ERROR_NETWORK` past its checks. Before that the module refuses a null output (either output for the length and the headers) with `INVALID_VALUE`, then an id that is not a live request with `INVALID_ID`.
- [sceHttpAbortRequest](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - answers `BEFORE_INIT` with no live context, `INVALID_ID` for an id that is not a live request and 0 otherwise, as the 13.60 module (`0x117d0`, then `0x1ef50`) does. The module also marks the request aborted and closes its socket while it connects; no request is sent here, and the response readers answer `BEFORE_SEND` before they look at that mark, so nothing else changes.
- [sceHttpAddRequestHeader and sceHttpRemoveRequestHeader](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - keep a header list on each template, connection and request, as the 13.60 module does (`0xe830`, `0xe5a0`): a connection or request copies its parent's list when created, a template starts with `User-Agent`, names are cut to 0xFFF bytes and values to 0xFFFF, and a removal drops every header whose name matches without case, else `NOT_FOUND` (`0x80431025`, also for a null name). Adding refuses a mode above 1, then an unknown id, then a null name or value. Overwrite removes matching headers even when the value is invalid. The initial `User-Agent` also uses the value limit and omits the console's system suffix. An unreadable name or value answers `INVALID_VALUE`, a host-safety choice.
- [Option setter checks](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - from the 13.60 module: the connect, send, receive and resolve timeouts and `sceHttpSetResolveRetry` store through one option setter (`0x23ff0`, options 4, 5, 6, 3 and 2) that answers `INVALID_ID` for an id that is not a live template, connection or request, then `INVALID_VALUE` for 0. Before the id, `SetResolveRetry` refuses a negative count, `SetResolveTimeOut` a value under 1,000,000 µs for a title built with SDK 1.70 or later, and `SetChunkedTransferEnabled` an unsigned value above 1 with SDK 3.00 or later. `SetRecvBlockSize`, `SetResponseHeaderMaxSize` and the callback setters take any value, null included. `SetRequestContentLength` and `AddQuery` take only a request; `AddQuery` refuses a null query first and does not test the init flag. `SetRequestContentLength` answers `BUSY` once sending has started, which never happens here.
- [TLS setting checks](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - from the 13.60 module: `sceHttpsEnableOption` and `sceHttpsDisableOption` (`0x15d30`, `0x15ea0`) refuse flags outside `0x20FF` with `INVALID_VALUE` before the id; `sceHttpsSetSslVersion` and `sceHttpsSetMinSslVersion` (`0x10370`) take a template or connection, and a request only for a title built before SDK 2.00; `sceHttpsSetSslCallback` (`0xffa0`) takes a template or connection. The verification flags `0x25` are listed under TLS settings without a connection.
- [sceHttpRedirectCacheFlush](../../../core/libs/prx/libSceHttp/Export.cpp) (libSceHttp) - answers `BEFORE_INIT` with no live context, `INVALID_ID` for an id that is not a live context and 0 otherwise, as the 13.60 module (`0x16c70`, then `0x1d900`) does. It empties the context's redirect cache, which stays empty here as no redirect is followed.
