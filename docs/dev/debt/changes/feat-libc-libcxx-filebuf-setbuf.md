# libc

## add Functional

- [libc++ filebuf setbuf](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc) - Buffer selection and ownership follow the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42). Allocation failure leaves the previous configuration available. Exact reuse of an owned allocation retains ownership when the requested size fits. An incompatible alias is rejected. Console execution is unverified.
