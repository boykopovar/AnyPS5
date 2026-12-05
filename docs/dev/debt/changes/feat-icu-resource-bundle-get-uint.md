# libSceIcu

## add Functional

- [ResourceBundle::getUInt](../../../core/libs/prx/libSceIcu/ResourceBundle.cpp) has unverified console ABI, field offsets and behavior. Its unsigned result and status handling follow ICU 68.2 [resbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/resbund.cpp) and [uresbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresbund.cpp). The guest x86-64 C++ object stores `fResource` at byte 8; the existing C adapter reads guest `fRes` at byte 172. Null resource, warning, prefailed and null-status behavior follows that adapter. Null objects, unreadable fields and address overflow throw rather than fault. Closes when: compared with a console-created ResourceBundle.
