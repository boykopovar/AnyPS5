# libSceFreeTypeOt

## change [FT_Select_Metrics, FT_Request_Metrics, FT_Match_Size]

- [FT_Select_Metrics, FT_Request_Metrics, FT_Match_Size](../../../core/libs/prx/libSceFreeTypeOt/src/SizeMetrics.cpp) (libSceFreeTypeOt) - console ABI and matching unverified. [Firmware 13.00 reported 2.4.11](https://github.com/boykopovar/AnyPS5/pull/15865). `FT_Match_Size` scans strikes even if an axis rounds to zero per [2.4.11](https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftobjs.c#L2481-L2526). Both dependency modes work. The other two follow 2.15.0. `FT_Select_Metrics` reads one strike and writes only metrics. `FT_Request_Metrics` reads no strikes and keeps partial updates. In 2.4.12 it returns void, differs for zero dimensions and oversized ppem and applies CELL only with both sizes set. Required null pointers and checked overflow throw. Failed guest copies throw in `FT_Select_Metrics` and return `Invalid_Argument` in the other two.
