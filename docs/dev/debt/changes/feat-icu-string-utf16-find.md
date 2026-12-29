# libSceIcu

## change [UTF-16 search, comparison and memory helpers]

- [UTF-16 search, comparison and memory helpers](../../../core/libs/prx/libSceIcu/Utf16Search.cpp) have no console verification. Their signatures and behavior follow ICU 78.1's [ustring.h](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unicode/ustring.h) and [ICU 78.1 ustring.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustring.cpp). The searches and code-point comparisons read each operand one code unit at a time, in ICU's order, through `GuestCopyIn` windows that stay inside one 4 KiB page, so they return wherever ICU returns before an unreadable page; a null or unreadable unit that ICU dereferences raises a guest fault. Defined null and zero-count shortcuts remain. A 32-bit length over `INT32_MAX` throws instead of narrowing. Closes when: compared with the console.
