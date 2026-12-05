# libSceIcu

## add Functional

- [ResourceBundle::getType](../../../core/libs/prx/libSceIcu/ResourceBundle.cpp) has unverified console ABI, field offsets and behavior. The x86-64 ICU 68.2 reference ([resbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/resbund.cpp), [uresbund.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresbund.cpp)) reads `fResource` at byte 8 and its `fRes` at byte 172. The existing public-type adapter maps compact string, table and array variants; reserved tags return `URES_NONE`, as does a null resource pointer. Null objects, inaccessible fields and address overflow throw instead of native invalid memory access. Guest ICU 68 storage is distinct from native ICU 78 test objects. Closes when: compared with a console-created ResourceBundle.
