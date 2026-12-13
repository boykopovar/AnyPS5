# libSceLibcInternal

## remove [_ZNSt7_MpunctIcEC2Emb]

## remove [_ZNSt7_MpunctIwEC2Emb]

## remove [_ZNSt10moneypunctIwLb0EEC1EPKcm]

## remove [_ZNSt10moneypunctIwLb0EEC1ERKSt8_Locinfomb]

## remove [_ZNSt10moneypunctIwLb0EEC1Em]

## remove [_ZNSt10moneypunctIwLb1EEC2ERKSt8_Locinfomb]

## add Functional

- [moneypunct<wchar_t> and _Mpunct construction](../../../core/libs/prx/libSceLibcInternal/Moneypunct.cpp) (libSceLibcInternal) - no module was read and no console measured. `_Locinfo` accepts only "C" and switches no locale, so every constructor reads the current `localeconv`. The `wchar_t` facets widen the bytes of Sony's narrow `lconv` fields where Dinkumware V6.00 in [crt.vc12 `xlocmon`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xlocmon#L91-L311) reads Microsoft's `_W_` fields. The `_Cvtvec` that file keeps after `_International` is not written. The facets get a host vtable whose slots call this library's `_Mpunct` virtuals. Otherwise the constructors, `_Init`, `_Makpat` and the deleting destructors follow that file; a null facet or `_Locinfo` throws.
