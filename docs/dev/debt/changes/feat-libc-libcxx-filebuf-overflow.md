# libc

## add Functional

- [libc++ filebuf overflow](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc) - The narrow put-area layout, write-mode transition, and conversion result handling follow the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42). AnyPS5 keeps temporary single-byte output out of the persistent put area. A full put area after failed conversion or writing can be retried with EOF. A new character is rejected when no put storage remains. Console execution is unverified.
