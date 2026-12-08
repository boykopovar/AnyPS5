# libSceHttp2

## change [libSceHttp2 pending exports]

- [libSceHttp2 pending exports](../../../core/libs/prx/libSceHttp2/Export.cpp) - 2 named callable exports were identified in the PS5 3.20 export table and cross-checked against firmware 13.60. Signatures and behavior remain unverified; declarations use the unknown-signature convention and throw through `NotImplemented_nid_no_patch`. Evidence: [3.20 export list](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceHttp2.c).

## add Functional

- [sceHttp2SetCookieRecvCallback, sceHttp2SetCookieSendCallback](../../../core/libs/prx/libSceHttp2/Export.cpp) (libSceHttp2) - not measured on a console. Signatures follow `libSceHttp`'s `HttpCookieRecvCallback` and `HttpCookieSendCallback`, callbacks and user arguments live in `Http2::Settings` (copied from template to request, rejecting non-template/request ids with `0x817B1100`, and throwing once transport exists). Callbacks are invoked only when a cookie box is bound; zero accepts storing or sending the box cookie and nonzero refuses it. Behaviour without a bound cookie box, positive nonzero return values, interaction with manually added `Cookie` headers, and active-request mutation remain unverified.
