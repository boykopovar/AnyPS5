# libSceIcu

## add Functional

- [Empty and aliasing UnicodeString constructors](../../../core/libs/prx/libSceIcu/UnicodeStringConstructors.cpp) - the default constructor, the null-pointer constructors and the constructor over a writable `uint16_t` buffer follow ICU 68.2 on its 64-byte object layout, including the bogus result for an invalid length or capacity. Unreadable or unwritable guest memory throws, where ICU faults. The constructors that convert from `char` still throw.
