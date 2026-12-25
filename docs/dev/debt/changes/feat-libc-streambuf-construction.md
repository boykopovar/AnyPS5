# libc

## add Functional

- [libc++ narrow stream buffer constructor](../../../core/libs/prx/libc/src/LibcxxStreambufLifecycle.cpp) (libc) installs the base vtable, constructs the embedded default locale and clears all six get and put pointers. The layout and constructor calls follow the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) archive. The firmware provider, behavior on retail hardware and RetroArch startup remain unverified.
