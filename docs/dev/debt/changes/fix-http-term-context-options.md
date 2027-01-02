# libSceHttp

## change [HTTP object options]

- [HTTP object options](../../../core/libs/prx/libSceHttp/src/Options.cpp) (libSceHttp) - defaults, copying, check order (`BEFORE_INIT` first) and per-context option removal on `sceHttpTerm` are unmeasured on a PS5 (defaults, copying and `BEFORE_INIT` follow [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/a808e76/src/core/libraries/network/http.cpp) for PS4). Terminating one context while another stays live leaves its epolls until the last `sceHttpTerm`; `sceHttpTerm` never clears `g_statusCallbacks` in `Export.cpp`. Templates with no live context id and connections or requests with no live parent stay until the last `sceHttpTerm`. `sceHttpSetDefaultAcceptEncodingGZIPEnabled` sets the gzip default per context (shadPS4 keeps one library value), `sceHttpUnsetEpoll` accepts templates and connections (shadPS4 only requests), and no request reaches the network to read these options.
