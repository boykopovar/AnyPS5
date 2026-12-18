# libSceIcu

## add Unknown function info

- [UnicodeString::getChar32Limit](../../../core/libs/prx/libSceIcu/UnicodeStringChar32Limit.cpp) (libSceIcu) - console ABI and the ICU 68 guest string layout remain unmeasured. The adapter uses the existing checked 64-byte guest-string reader and pinned ICU 78.1's boundary method, matching [ICU 68.2 unistr.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp): an offset inside a surrogate pair advances past the pair; offsets outside the string return its UTF-16 length. Unreadable objects or string storage throw; the console's invalid-memory behavior is unverified. Closes when: measured on a PS5.
