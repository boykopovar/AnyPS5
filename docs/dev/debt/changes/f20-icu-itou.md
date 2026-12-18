# libSceIcu

## add Unknown function info

- [uprv_itou](../../../core/libs/prx/libSceIcu/Itou.cpp) (libSceIcu) has not been measured on a PS5. Its signature and formatting follow ICU 68.2 [ustrfmt.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ustrfmt.cpp), delegated to the matching pinned ICU 78.1 routine: uppercase digits, low-digit truncation, zero padding, conditional termination and the first-digit write for nonpositive capacity. Radices outside the documented 2..36 domain and null/unwritable outputs throw; console invalid-input behavior is unverified. A checked host temporary is used before the output write. Closes when: measured on a PS5.
