# libc

## add Functional

- [Narrow libc++ filebuf imbue](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc, NID `9ElXng7hAjI`) follows the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) for the virtual sync, codecvt lookup, and transfer of borrowed, embedded, and owned storage. A failed allocation leaves the previous facet and buffers installed. Replacing the external buffer clears its pending window to prevent subsequent I/O from using stale addresses. Console execution remains unverified.
