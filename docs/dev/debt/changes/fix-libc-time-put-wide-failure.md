# libc

## change [std::__sce_v2 time_put<char> and time_put<wchar_t>]

- [std::__sce_v2 time_put<char> and time_put<wchar_t>](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc) follow the `libc.prx` bundled with PPSA03671 (J03848509), read from its disassembly and run. Their text is this library's `strftime` and `wcsftime` output, so the entries for those apply, `%z` and `%Z` among them. When `wcsftime` fails with `EINVAL` and the stream's exception mask has a bit of the resulting state, `time_put<wchar_t>` sets badbit and throws `std::__sce_v2::ios_base::failure` through `ios_base::_Throw`; the failure's message, error code and category are this library's `ios_base::badbit set` text and `iostream_category` code 1, unverified against the module.
