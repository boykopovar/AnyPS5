# libSceIcu

## add Unknown function info

- [UnicodeString::getChar32Start](../../../core/libs/prx/libSceIcu/UnicodeStringChar32Start.cpp) (libSceIcu) - console ABI and the ICU 68 guest string layout remain unmeasured. The adapter uses the existing checked 64-byte guest-string reader and pinned ICU 78.1's boundary method, matching [ICU 68.2 unistr.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp): a trail surrogate in a valid pair moves back one unit; offsets outside the string return zero. Unreadable objects or string storage throw; the console's invalid-memory behavior is unverified. Closes when: measured on a PS5.
