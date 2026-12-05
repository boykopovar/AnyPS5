# libc

## add Functional

- [Narrow libc++ filebuf underflow](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc) - The get-area refill, putback bytes, and codecvt input behavior were compared with the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) object on Linux. The complete narrow filebuf vtable and console execution remain unverified.
