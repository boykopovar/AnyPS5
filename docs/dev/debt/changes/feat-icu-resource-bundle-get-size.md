# libSceIcu

## add Functional

- [ResourceBundle::getSize](../../../core/libs/prx/libSceIcu/ResourceBundle.cpp) follows ICU 68.2 [resbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/resbund.cpp) and [uresbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresbund.cpp). The x86-64 layout uses the `ResourceBundle::fResource` pointer at byte 8 from [resbund.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/resbund.h) and `UResourceBundle::fSize` at byte 192 from [uresimp.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresimp.h). It returns zero for a null resource pointer; null objects, unreadable fields and address overflow throw. Console ABI, field offsets and behavior remain unverified. Closes when: compared with a console-created ResourceBundle.
