# libc

## add Functional

- [libc++ ios_base](../../../core/libs/prx/libc/src/LibcxxIosInit.cpp) (libc) - `ios_base::init`, `getloc`, `imbue` and `swap` follow LLVM libc++ 17.0.6. `swap` leaves the vtable and stream buffer of each object in place and calls no callback; RetroArch cores (PPSA99169, #5927) import it. Initialized streams switch to the `ios_base` vtable before erase callbacks, as in the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42). An exception from an erase callback propagates in AnyPS5. The SDK terminates in that case. `move`, `register_callback`, `iword` and `pword` remain unexported. Console execution is unverified.
