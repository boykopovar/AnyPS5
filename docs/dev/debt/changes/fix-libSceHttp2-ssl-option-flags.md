# libSceHttp2

## add Functional

- [sceHttp2SslEnableOption, sceHttp2SslDisableOption flags](../../../core/libs/prx/libSceHttp2/Export.cpp) (libSceHttp2) - flags 0x2, 0x80, 0x2000 and, for enable only, 0x100 are accepted and stored: firmware 13.60's `libSceHttp2.sprx` enable rejects only `0xffffde40` (0xb26) and disable only `0xffffdf40` (0xc56). Other rejected bits return `0x817b11fe` before the id is looked up. Disable with any bit of 0x25 returns `0x817b5224` when the stored flags include 0x100, as in the 13.60 reading (0xc92..0xcaf); accepted disable values clear their stored bits. Before that, 13.60 also asks a system-state check (0x1a7f0) whether bits 0x25 may be cleared; that check is not modelled, so here it always allows them. A TLS connection whose stored flags include a bit outside 0x3d throws `NotImplemented`, since the transport models only 0x3d; the console transport's use of those bits is not modelled.
