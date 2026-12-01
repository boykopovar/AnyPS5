# libSceIcu

## add Functional

- [ResourceBundle::getInt](../../../core/libs/prx/libSceIcu/ResourceBundle.cpp) has unverified console ABI, layout and behavior. It follows ICU 68.2 [resbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/resbund.cpp), [uresbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresbund.cpp) and [uresdata.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresdata.h): guest x86-64 `fResource` is at byte 8, the resource word at byte 172, and integers are signed 28-bit values. Null objects, inaccessible fields and address overflow throw instead of faulting. Closes when: compared with a console-created resource bundle.
