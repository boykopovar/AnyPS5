# libSceNpCommon

## add Unknown function info

- [String-to-integer guest outputs](../../../core/libs/prx/libSceNpCommon/Strings.cpp) - `sceNpStrToInt32`, `sceNpStrToInt64`, `sceNpStrToUInt32` and `sceNpStrToUInt64` write the optional parsed length and then the value with checked guest writes, in the same order as before. A non-null unwritable output returns `0x80558009` (invalid argument), as the integer-to-string exports do, instead of faulting the host. The source string is read through page-bounded guest copies; returning `0x80558009` for a null or unreadable source is a host-safety fallback that preserves `errno` and leaves the value and parsed-length outputs unchanged, and an inaccessible read after a readable prefix is accepted only when parsing stops before the end of that prefix. The console's result for unwritable or unreadable pointers was not measured.
