# libSceIcu

## remove [ICU calendar exports]

## add Functional

- [ICU calendar data](../../../core/libs/prx/libSceIcu/Calendar.cpp): this build ships no time zone, supplemental or locale data. Until a guest registers `icudt78l` data with `udata_setCommonData`, `ucal_open` and `ucal_getKeywordValuesForLocale` throw `NotImplemented_nid_no_patch`, because ICU answers a missing zone with GMT and a success status. A title's own ICU 68 data does not satisfy this. A registered package that lacks only a requested locale falls back to `root` as in ICU. Closes when: the build ships that data.
- [ICU calendar versions](../../../core/libs/prx/libSceIcu/Calendar.cpp): the `ucal_*` exports run ICU 78.1 with time zone data 2025b and CLDR 48, not the console's ICU 68.2, so zone rules, zone lists, names, week data and non-Gregorian calendars can differ, and 78.1 also honours the `fw` locale keyword and rejects out-of-range date arithmetic that 68.2 wraps. The default zone is the host's. Unverified on a console. Closes when: compared with the console.
- [ICU calendar inputs](../../../core/libs/prx/libSceIcu/Calendar.cpp) that throw `NotImplemented_nid_no_patch`: a null `UErrorCode`, except where ICU returns 0 for it; a non-null calendar that `ucal_open` or `ucal_clone` did not return or that is closed; an `ucal_get` field outside 0..22, which 68.2 reads past its field array; a NaN date, which 68.2 stores; and a Gregorian open with a locale of 239 to 257 characters, where 68.2 can overflow its buffer. A null calendar that ICU dereferences and inaccessible guest memory fault. Closes when: compared with the console.
- [ICU time zone exports](../../../core/libs/prx/libSceIcu/Calendar.cpp): `ucal_getDefaultTimeZone`, `ucal_getCanonicalTimeZoneID`, `ucal_getTimeZoneDisplayName`, `ucal_openTimeZones` and `ucal_openTimeZoneIDEnumeration` implement only their early returns and throw `NotImplemented_nid_no_patch` otherwise. Closes when: those are implemented.
