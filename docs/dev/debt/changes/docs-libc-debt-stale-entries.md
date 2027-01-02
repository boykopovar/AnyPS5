# libc

## change [swprintf_s and vswprintf_s]

- [swprintf_s and vswprintf_s](../../../core/libs/prx/libc/src/FormattingWide.cpp) (libc) - follow the same titles' rules with their own names, but return 0 for every violation. Output that does not fit stores `size - 1` units, clears the first and reports "<name>: buffer overflow" with `ERANGE`, which also follows a `%n` or null string report when the text before it already filled the buffer. Argument and encoding checks match `snwprintf_s`.

## change [_WStod, _WStof and _WStold]

- [_WStod, _WStof and _WStold](../../../core/libs/prx/libc/src/Strings.cpp) (libc) parse only the leading ASCII characters. The console module parses wide text directly. The `_Stod` entry above also applies to the double wrapper.
