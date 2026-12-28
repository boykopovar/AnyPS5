# libSceIcu

## add Functional

- [UVector32](../../../core/libs/prx/libSceIcu/UVector32.cpp) (libSceIcu) - 32 exports have no console ABI or behavior verification. The 32-byte object, the vtable (destructors, then `getDynamicClassID`) and the behavior follow ICU 68.2's [uvectr32.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.h) and [uvectr32.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.cpp). Constructed objects have no RTTI, so a guest `dynamic_cast` or `typeid` on them fails. A vector, element or status that cannot be read or written throws. Closes when: compared with the console.
