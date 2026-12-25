# libkernel

## add Functional

- [Startup errno on macOS](../../../core/libs/prx/libkernel/Pthread/src/MainThreadMacOs.cpp) (libkernel) - the host main thread of a program that links libkernel does not reach `main` with `errno` 0: the CoreFoundation initializer leaves `ESRCH`, and `libswiftCore`, which CoreFoundation loads, leaves `ENOTTY` from `isatty` after the libc and libkernel initializers when a standard descriptor is not a terminal (macOS 27.2, arm64 and x86-64 under Rosetta). The guest starts on its own thread with `errno` 0. `guest_host_streams` checks the startup `errno` of its closed-stdin child only on Linux and Windows, so on macOS it is untested whether the libkernel initializers keep `errno`; `guest_time_startup_errno` checks the libc ones there.
