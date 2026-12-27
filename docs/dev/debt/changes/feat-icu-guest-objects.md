# libSceIcu

## add Functional

- [Guest object lifetime](../../../core/libs/prx/libSceIcu/UObject.cpp) follows the [ICU 68.2 object base](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uobject.cpp). UMemory has no fields to assign. The base UObject destructor has no resources to release and its dynamic class ID is null. The guest vtable has no C++ RTTI descriptor. Allocation hooks and the guest layout have not been compared with a console. Closes when: compared with the console, including a guest using RTTI.
