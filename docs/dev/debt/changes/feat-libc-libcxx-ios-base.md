# libc

## add Functional

- [libc++ ios_base](../../../core/libs/prx/libc/src/LibcxxIosInit.cpp) (libc) - `ios_base::init`, `getloc` and `imbue` follow LLVM libc++ 17.0.6. Initialized streams switch to the `ios_base` vtable before erase callbacks, as in the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42). An exception from an erase callback propagates in AnyPS5. The SDK terminates in that case. `register_callback`, `iword`, `pword` and `copyfmt` remain unexported. Console execution is unverified.
