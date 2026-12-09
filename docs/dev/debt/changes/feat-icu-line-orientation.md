# libSceIcu

## add Functional

- [Line layout orientation](../../../core/libs/prx/libSceIcu/RightToLeft.cpp) (libSceIcu) - `uloc_getLineOrientation` is not compared with a console. It follows [ICU 68.2 `_uloc_getOrientationHelper`](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locresdata.cpp#L151-L220): the locale is canonicalized into a `ULOC_FULLNAME_CAPACITY` (157-byte) buffer, so a longer canonical ID sets `U_BUFFER_OVERFLOW_ERROR`, and the first letter of the `layout/lines` string found by `uloc_getTableStringWithFallback` gives the result, any other letter setting `U_INTERNAL_PROGRAM_ERROR`. A null locale uses the module default. The resource lookup sees only this host library's data, so console bundles can differ. A failing incoming status returns `ULOC_LAYOUT_UNKNOWN` unchanged; a null or unreadable status or an unreadable locale throws. Closes when: compared with a console.
