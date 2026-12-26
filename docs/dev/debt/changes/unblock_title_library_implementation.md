# libc

## add Functional

- [std::__1::basic_istream<char> sentry and arithmetic extractors](../../../core/libs/prx/libc/src/LibcxxIstreamExtract.cpp) (libc) - implements `sentry::sentry(basic_istream&, bool)` (C1/C2) and `operator>>` for `bool`, `short`, `unsigned short`, `int`, `unsigned int`, `long`, `unsigned long`, `long long`, `unsigned long long`, `float`, `double` and `void*` in the classic C locale (`skipws`, `boolalpha`, `dec`/`oct`/`hex`, `tie` flush with cycle guard). Non-classic locale `ctype`/`num_get` facets, `long double&` extraction, and throwing `std::__1::ios_base::failure` when `exceptions()` matches a newly set state bit remain unimplemented. Unverified on console hardware.
