# libSceIcu

## remove | `ures_getByKey` |

## remove | `ures_getStringByKey` |

## remove | `ures_open` |

## remove [ICU date-time pattern generator exports]

## remove [ICU date interval format exports]

## remove [ICU formatted value exports]

## remove [ICU locale display names exports]

## remove [ICU list formatter exports]

## remove [ICU plural rules exports]

## remove [ICU relative date-time formatter exports]

## remove [ICU resource bundle exports]

## add Functional

- [ExtraHost.cpp](../../../core/libs/prx/libSceIcu/ExtraHost.cpp) (libSceIcu) - delegates ICU-2 C APIs (`udtitvfmt_*`, `ulistfmt_*`, `udatpg_*`, `unumsys_*`, `uplrules_*`, `ureldatefmt_*`, `ufmtval_*`, `uldn_*`, `ures_*`) to bundled host ICU 78 with `UCONFIG_NO_FILE_IO=1`; locale bundles without embedded data return `U_MISSING_RESOURCE_ERROR`, and `ures_getValueWithFallback` / `ures_getAllItemsWithFallback` return `U_UNSUPPORTED_ERROR` pending `icu_68::ResourceDataValue` / `ResourceSink` ABI bridging. Closes when: measured on a PS5
