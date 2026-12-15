# libSceLibcInternal

## remove `_ZNSt10moneypunctIwLb0EEC2EPKcm`

## remove `_ZNSt10moneypunctIwLb0EEC2ERKSt8_Locinfomb`

## remove `_ZNSt10moneypunctIwLb0EEC2Em`

## remove `_ZNSt10moneypunctIwLb0EED0Ev`

## remove `_ZNSt10moneypunctIwLb0EED1Ev`

## remove `_ZNSt10moneypunctIwLb0EED2Ev`

## remove `_ZNSt10moneypunctIwLb1EE7_GetcatEPPKNSt6locale5facetEPKS1_`

## remove `_ZNSt10moneypunctIwLb1EEC1EPKcm`

## remove `_ZNSt10moneypunctIwLb1EEC1ERKSt8_Locinfomb`

## remove `_ZNSt10moneypunctIwLb1EEC1Em`

## remove `_ZNSt10moneypunctIwLb1EEC2EPKcm`

## remove `_ZNSt10moneypunctIwLb1EEC2Em`

## remove `_ZNSt10moneypunctIwLb1EED1Ev`

## remove `_ZNSt10moneypunctIwLb1EED2Ev`

## remove `_ZNSt7_MpunctIcE5_InitERKSt8_Locinfob`

## remove `_ZNSt7_MpunctIcEC2EPKcmbb`

## remove `_ZNSt7_MpunctIcED1Ev`

## remove `_ZNSt7_MpunctIwE5_InitERKSt8_Locinfob`

## remove `_ZNSt7_MpunctIwEC2EPKcmbb`

## remove `_ZNSt7_MpunctIwED1Ev`

## add Functional

- [moneypunct<wchar_t> base constructors, destructors and _Getcat, _Mpunct _Init, named constructor and D1](../../../core/libs/prx/libSceLibcInternal/Moneypunct.cpp) (libSceLibcInternal) - no module was read and no console measured. These 20 exports follow Dinkumware V6.00 in [crt.vc12 `xlocmon`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xlocmon#L91-L311): `C2` builds what `C1` builds, `D1` and `D2` run `_Tidy`, `_Init` fills the facet from the current `localeconv` for the `_International` the caller stored, and `moneypunct<wchar_t, true>::_Getcat` builds the facet from `_Locinfo` of the locale's name with `_Isdef` set, using an empty name for a locale without an implementation. A null facet, `_Locinfo` or locale throws where the source dereferences it. `_Locinfo` opens only "C", so `_Getcat` for any other locale throws.
