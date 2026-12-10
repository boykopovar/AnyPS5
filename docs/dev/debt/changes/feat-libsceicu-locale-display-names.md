# libSceIcu

## add Functional

- [Locale, language, and keyword display names](../../../core/libs/prx/libSceIcu/LocaleDisplay.cpp) use the bundled ICU locale data and its fallback strings. Null locale or display-locale IDs resolve to the guest default. Following [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locdispnames.cpp), a null status passed to the language lookup faults. A null keyword with valid output arguments also faults on the missing-data fallback path. Console translation data and behavior have not been verified.
