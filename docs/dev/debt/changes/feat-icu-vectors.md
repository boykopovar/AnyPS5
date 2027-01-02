# libSceIcu

## add Functional

- [UVector, UStack and UVector32](../../../core/libs/prx/libSceIcu/VectorObject.cpp) (libSceIcu) - ICU's internal vector classes, also in [Vector32Object.cpp](../../../core/libs/prx/libSceIcu/Vector32Object.cpp), are not compared with the console. They follow ICU 68.2 [uvector.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvector.cpp) and [uvectr32.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.cpp), which the `icu_68` names imply, because the bundled ICU 78.1 changed `UVector`. The upper half of an integer key or a sorted integer is 0 where ICU leaves it undefined, and the vtables carry no type information. Null or unreadable objects, elements, status or callbacks call `GuestFault_nid_no_patch`. Closes when: compared on a PS5.
