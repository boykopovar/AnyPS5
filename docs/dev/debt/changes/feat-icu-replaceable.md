# libSceIcu

## add Functional

- [Replaceable base members](../../../core/libs/prx/libSceIcu/UnicodeSetObject.cpp) use the guest virtual table already used for set matching. The [ICU 68.2 base class](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/rep.h) has no data to copy or free in place. It reports metadata, inherits a null dynamic class ID and supplies no clone. The table carries no C++ RTTI descriptor. Unverified on a console. Closes when: compared with a console, including guest subclasses.
