# libc

## add Functional

- [Narrow libc++ filebuf putback](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc, NID `C6dDxH0wPXM`) follows the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) behavior for unget, read-only matching, output-mode replacement, and the get-area boundary. An output-mode replacement writes the low byte and returns the original integer. Invalid guest pointers are guarded. Console execution remains unverified.
