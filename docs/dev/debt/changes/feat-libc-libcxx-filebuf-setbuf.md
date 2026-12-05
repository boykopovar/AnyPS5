# libc

## add Functional

- [libc++ filebuf setbuf](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc) - Buffer selection and ownership follow the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42). Allocation failure leaves the previous configuration available. Reusing an owned allocation at its exact start and size retains ownership. Any other overlap with an owned allocation is rejected. Console execution is unverified.
