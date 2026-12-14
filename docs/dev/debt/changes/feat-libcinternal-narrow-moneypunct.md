# libSceLibcInternal

## remove [_ZNSt10moneypunctIcLb0EEC1EPKcm]

## remove [_ZNSt10moneypunctIcLb0EEC1ERKSt8_Locinfomb]

## remove [_ZNSt10moneypunctIcLb0EEC1Em]

## remove [_ZNSt10moneypunctIcLb0EEC2EPKcm]

## remove [_ZNSt10moneypunctIcLb0EEC2ERKSt8_Locinfomb]

## remove [_ZNSt10moneypunctIcLb0EEC2Em]

## remove [_ZNSt10moneypunctIcLb0EED1Ev]

## remove [_ZNSt10moneypunctIcLb0EED2Ev]

## remove [_ZNSt10moneypunctIcLb1EEC1EPKcm]

## remove [_ZNSt10moneypunctIcLb1EEC1ERKSt8_Locinfomb]

## remove [_ZNSt10moneypunctIcLb1EEC1Em]

## remove [_ZNSt10moneypunctIcLb1EEC2EPKcm]

## remove [_ZNSt10moneypunctIcLb1EEC2ERKSt8_Locinfomb]

## remove [_ZNSt10moneypunctIcLb1EEC2Em]

## remove [_ZNSt10moneypunctIcLb1EED1Ev]

## remove [_ZNSt10moneypunctIcLb1EED2Ev]

## add Functional

- [moneypunct<char> construction and destruction](../../../core/libs/prx/libSceLibcInternal/Moneypunct.cpp) (libSceLibcInternal) - no module was read and no console measured. Implements the 12 `moneypunct<char, false/true>` constructors (`C1`/`C2`) and 6 destructors (`D0`/`D1`/`D2`, replacing the delete-only `D0` stubs); `_Getcat` stays unimplemented. `_Locinfo` accepts only `"C"` and switches no locale, so constructors read current `localeconv`. The `_Cvtvec` that Dinkumware V6.00 in [crt.vc12 `xlocmon`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xlocmon#L91-L311) keeps after `_International` is not written; facets get a host vtable calling this library's `_Mpunct<char>` virtuals. Otherwise constructors, `_Init`, `_Makpat`, `_Tidy`, owned string cleanup and destructors follow that file; null facet/`_Locinfo` throws `std::invalid_argument` (console fault behavior unmeasured).
