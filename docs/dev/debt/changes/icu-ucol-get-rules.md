# libSceIcu

## add Functional

- [ucol_getRules](../../../core/libs/prx/libSceIcu/Collator.cpp) returns the collator-owned UTF-16 tailoring rules and their length from pinned [ICU 78.1](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/i18n/ucol.cpp#L551-L564). It accepts registered owned and borrowed collators. Null, foreign or closed handles and invalid length outputs throw. Exact rules may differ on the console's ICU 68.2. Closes when: compared with the console for the same locale and collation type.
