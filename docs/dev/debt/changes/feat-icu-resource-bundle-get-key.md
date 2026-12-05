# libSceIcu

## add Functional

- [ResourceBundle::getKey](../../../core/libs/prx/libSceIcu/ResourceBundle.cpp) has no console ABI, layout or behavior verification. The x86-64 `fResource` pointer at byte 8 follows ICU 68.2 [resbund.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/resbund.h); the borrowed key at resource byte 0 follows [uresimp.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresimp.h) and `ures_getKey` in `uresbund.cpp` at the same commit. A null resource returns null; the key pointer is returned without reading its text. Null objects, unreadable fields and address overflow throw rather than fault. Closes when: compared with a console-created ResourceBundle.
