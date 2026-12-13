# libc

## add Functional

- [Narrow libc++ filebuf positioning](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc) - The file-position storage, virtual synchronization, fixed-width scaling, and saved conversion state follow the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) object tested on Linux. AnyPS5 rejects a scaled offset outside the signed 64-bit range. Console execution remains unverified.
