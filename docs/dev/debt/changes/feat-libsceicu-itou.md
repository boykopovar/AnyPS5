# libSceIcu

## add Functional

- [uprv_itou](../../../core/libs/prx/libSceIcu/NumberString.cpp) has no console ABI or behavior verification. It follows ICU 68.2's [ustrfmt.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ustrfmt.cpp), from which its signature is taken; its NID matches the ICU 68 name. As there, at least one digit is written whatever the capacity, and a minimum width above the capacity writes past it. A null buffer and a radix of 0, on which that source would dereference null and divide by zero, throw, and so does a buffer that cannot be written. Closes when: compared with the console.
