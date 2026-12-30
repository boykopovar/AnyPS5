# libSceIcu

## change [ICU date interval format exports]

- [ICU date interval format exports](../../../core/libs/prx/libSceIcu/DateIntervalFormat.cpp) run on [ICU 78.1](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/i18n/udateintervalformat.cpp) with bundled locale, time-zone and numbering-system data, whereas older firmware such as 3.20 used ICU 68.2. A null locale uses the guest default locale. In `udtitvfmt_open`, a null skeleton or time-zone pointer is accepted with zero length (a null zone uses the guest default time zone) and returns null with `IllegalArgument` for nonzero lengths. Null formatters or calendars in formatting calls, null or inaccessible `UErrorCode` pointers, and inaccessible locale, skeleton or zone string pointers fault; foreign or closed handles throw `NotImplemented_nid_no_patch`. Console ABI and behavior remain unverified. Closes when: compared with a console.
