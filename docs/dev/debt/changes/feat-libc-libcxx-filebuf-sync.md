# libc

## add Functional

- [libc++ filebuf sync](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc) - The narrow filebuf layout and synchronization follow the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42). AnyPS5 reports a sync error if unshift returns partial without emitting bytes or changing the conversion state. A retry with an unchanged buffer and state cannot complete the shift. Console execution is unverified.
