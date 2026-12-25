# libc

## change [std::__sce_v2 resetiosflags, setiosflags, setbase and setprecision]

- [std::__sce_v2 resetiosflags, setiosflags, setbase and setprecision](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc, NIDs `HeqRSMqwwwY`, `lztvX9nXnR8`, `IqXrM0jIFDw`, `3EDeSsnqsYc`) follow the `libc.prx` bundled with PPSA03671 v01.001.005 (J03848509): each returns the function and its argument, and the function changes the 32-bit flags at 0x18 or the 64-bit precision at 0x20 of a versioned `ios_base`. `setiosflags` clears the high bits it does not set and `setbase` clears the base field for any base other than 8, 10 or 16, as the module does. This libc exports no versioned stream class, so they only suit streams laid out by a title's own `libc.prx`. A null stream calls `GuestFault_nid_no_patch`, since the console faults there. Console execution and other firmware or SDK versions are unverified.
