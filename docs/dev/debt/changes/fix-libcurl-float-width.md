# libcurl

## change [Formatting]

- [Formatting](../../../core/libs/prx/libcurl/src/CurlFormat.cpp) - `curl_m[v]snprintf`, `curl_m[v]sprintf`, `curl_m[v]aprintf`, `curl_m[v]fprintf` and `curl_m[v]printf` follow curl 7.81.0 `lib/mprintf.c` (LP64 sizes, no `I32`/`I64`), formatting floats via guest `snprintf` instead of console `sprintf`. Digits match [libc](libc.md) `%e, %f and %g` (as on console), so they differ from host builds on exact ties and past 17 significant digits (`%.0f` of 2.5 is `3` here and `2` in a Windows host build). Stream calls pass guest `FILE*` to `fputc` unchecked (NULL/invalid unguarded). Undefined cases throw: unread arg position, >128 conversions, float output that does not fit the 326-byte buffer, unwritable `%n` target. `+inf` with precision does not hang (curl 8.22.0); negative dynamic float widths left-align with positive width (unlike curl 7.81.0). Console output is unverified. Labels: console, tested
