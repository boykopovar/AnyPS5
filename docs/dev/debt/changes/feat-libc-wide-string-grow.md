# libc

## add Functional

- [libc++ wide string growth](../../../core/libs/prx/libc/src/LibcxxWideStringGrow.cpp) (libc) - The Azahar import uses 16-bit guest characters and the legacy SDK growth helper. The helper allocates storage and preserves the size word. Its caller fills inserted characters, writes the terminator, and sets the new size. The console provider and full title execution are unverified.
