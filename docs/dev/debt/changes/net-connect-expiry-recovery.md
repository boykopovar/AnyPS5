# libSceNet

## change [sceNetSetsockopt, sceNetGetsockopt and sceNetConnect]

- [sceNetSetsockopt, sceNetGetsockopt and sceNetConnect](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - console results after the first retry are unmeasured. A firmware 13.60 payload connecting to an unroutable address got EAGAIN on timeout with SO_ERROR 0 (timeouts of 1,500,000 and 200,000 microseconds) and EADDRINUSE on the first immediate retry. The host leaves the attempt running. Retries report EADDRINUSE while it is pending, EISCONN after connection, or ECONNREFUSED after failure. Option 0x1109 is a signed microsecond timeout for blocking stream connects. Zero waits without a limit and negative values fail with EINVAL. A value of 1 read back as 1000 on the console and as 1 here. Codex PS5 (PPSA99105) sets 1,500,000 before connecting to its local service.
