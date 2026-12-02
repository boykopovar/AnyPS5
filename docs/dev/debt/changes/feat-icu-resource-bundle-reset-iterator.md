# libSceIcu

## add Functional

- [ResourceBundle::resetIterator](../../../core/libs/prx/libSceIcu/ResourceBundle.cpp) has unverified console ABI, field offsets and behavior. It follows ICU 68.2 [resbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/resbund.cpp) and [uresbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresbund.cpp), reading the x86-64 C++ object's resource pointer at byte 8 and setting the guest ICU68 resource index at byte 188 to -1. Null resource pointers do nothing. Null objects, inaccessible fields, unwritable index storage and address overflow throw rather than fault. Closes when: compared with a console-created ResourceBundle.
