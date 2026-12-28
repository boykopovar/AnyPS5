# libSceIcu

## add Functional

- [ParsePosition](../../../core/libs/prx/libSceIcu/ParsePosition.cpp) (libSceIcu) - 12 exports have no console ABI or behavior verification. The 16-byte object, the vtable (destructors, then `getDynamicClassID`) and the behavior follow ICU 68.2's [parsepos.h](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/parsepos.h). Constructed objects have no RTTI, so a guest `dynamic_cast` or `typeid` on them fails. The destructors leave the object as it is. An object that cannot be read or written throws. Closes when: compared with the console.
