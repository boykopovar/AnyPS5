# libSceIcu

## add Functional

- [ICU locale display names exports](../../../core/libs/prx/libSceIcu/LocaleDisplayNames.cpp) follow the `uldn_` C API of ICU 68.2 ([locdspnm.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/locdspnm.cpp) 924-1108) on vendored ICU4C 78.1 `LocaleDisplayNames`. Names come from `lang` and `region` data the guest registers with `udata_setCommonData`, so the strings are those of the 78.1 code with that data, not of CLDR 38, and 78.1 retries canonicalized language codes (ICU-20870) where 68.2 does not; without data the codes are echoed. The guest buffer gets what ICU writes into it, including partial text on `U_BUFFER_OVERFLOW_ERROR`. A null `UErrorCode` throws `NotImplemented_nid_no_patch`; unknown or closed handles and unreadable or unwritable guest memory fault. No title is known to import these exports. Unverified on a console. Closes when: compared with the console.

## add Functional

- [ICU plural rules keyword and selection exports](../../../core/libs/prx/libSceIcu/PluralRules.cpp) implement only the early returns of ICU 68.2 [upluralrules.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/i18n/upluralrules.cpp): for a failing `UErrorCode` (above zero) `uplrules_getKeywords` (159-180) returns null and `uplrules_selectWithFormat` (138-157) returns 0, status untouched; a null `UPluralRules`, and for the second one a null `UNumberFormat` or a keyword buffer and capacity that disagree, set `U_ILLEGAL_ARGUMENT_ERROR`. Valid calls, a null `UErrorCode` and every path that needs the objects throw `NotImplemented_nid_no_patch`. Unverified on a console. Closes when: those are implemented and compared with the console.

## add Functional

- [udtitvfmt_resultAsValue](../../../core/libs/prx/libSceIcu/DateIntervalFormat.cpp) implements only the early returns of ICU 68.2 ([formattedval_impl.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/i18n/formattedval_impl.h) 266-270, `IcuCApiHelper::validate` in [capi_helper.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/capi_helper.h) 52-66): null with the status untouched for a failing `UErrorCode` (above zero), and null with `U_ILLEGAL_ARGUMENT_ERROR` for a null result. A non-null result, whose magic number is read next, and a null `UErrorCode` throw `NotImplemented_nid_no_patch`. Unverified on a console. Closes when: those are implemented and compared with the console.

## add Functional

- [ulistfmt_resultAsValue](../../../core/libs/prx/libSceIcu/ListFormatter.cpp) implements only the early returns of ICU 68.2 ([formattedval_impl.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/i18n/formattedval_impl.h) 266-270, `IcuCApiHelper::validate` in [capi_helper.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/capi_helper.h) 52-66): null with the status untouched for a failing `UErrorCode` (above zero), and null with `U_ILLEGAL_ARGUMENT_ERROR` for a null result. A non-null result, whose magic number is read next, and a null `UErrorCode` throw `NotImplemented_nid_no_patch`. Unverified on a console. Closes when: those are implemented and compared with the console.
