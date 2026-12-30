# libSceHttp2

## add Functional

- [sceHttp2SendRequestAsync](../../../core/libs/prx/libSceHttp2/Export.cpp) - validates and copies `post_data` before installing the transport, so on a request without a transport a body copy failure returns `0x817B11FE` (host fallback for an unreadable guest pointer) with request settings still mutable and no transport installed; a prior synchronous send keeps its transport and freezes settings; the `APS5_NET_DISCONNECTED` path uses that owned copy and returns the error synchronously instead of completing with it. A second send submission while a send is in flight or its completion is unconsumed returns `0x817b1021` (`SCE_HTTP2_ERROR_BUSY`), following firmware 11.00's check at `0x4b02`; whether the console clears busy only when `sceHttp2WaitAsync` consumes the completion and its validation order are inferred, not measured. Closes when: measured on a PS5
