# libSceIcu

## add Functional

- [ResourceBundle::hasNext](../../../core/libs/prx/libSceIcu/ResourceBundle.cpp) has unverified console ABI, field offsets and behavior. It follows ICU 68.2 [resbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/resbund.cpp) and [uresbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresbund.cpp), reading the x86-64 object resource pointer at byte 8 and guest iteration index and size at bytes 188 and 192. A null resource returns false. Null objects, unreadable fields and address overflow throw rather than fault. A corrupt size of `INT32_MIN` throws because native subtraction is undefined; other comparisons use widened arithmetic. Closes when: compared with a console-created ResourceBundle.
