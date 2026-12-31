# libSceHttp2

## add Functional

- [sceHttp2SendRequestAsync](../../../core/libs/prx/libSceHttp2/Export.cpp) - validates and copies `post_data` before installing the transport, so on a request without a transport a body copy failure returns `0x817B11FE` (host fallback for an unreadable guest pointer) with request settings still mutable and no transport installed; a prior synchronous send keeps its transport and freezes settings; the `APS5_NET_DISCONNECTED` path uses that owned copy and returns the error synchronously instead of completing with it. A second send submission while an asynchronous operation is in flight returns `0x817b1021` (`SCE_HTTP2_ERROR_BUSY`); a send submitted while a finished completion awaits `sceHttp2WaitAsync` is accepted, as on `main`. Firmware 11.00 has such a check at `0x4b02`; whether the console refuses a submission while a completion is waiting and the check's validation order are inferred, not measured. Closes when: measured on a PS5
