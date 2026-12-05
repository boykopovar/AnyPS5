# libc

## add Functional

- [libc++ narrow stream buffer destructor](../../../core/libs/prx/libc/src/LibcxxStreambufLifecycle.cpp) (libc) restores the base vtable and releases the embedded locale without deallocating the stream. The object layout, address point and destructor calls follow the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) archive. The firmware provider, layout and behavior on retail hardware, and RetroArch startup remain unverified.
