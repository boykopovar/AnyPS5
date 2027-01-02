# libc

## add Functional

- [Nested host catches on macOS](../../../core/libs/prx/libc/src/exception/Exports.cpp) (libc) - host code on macOS enters a `catch` through libc++'s `__cxa_begin_catch`, since libc does not export it there. A host `catch` that takes a guest exception while a host frame is still in a `catch` of another guest exception ends the process with `libc++abi: terminating due to uncaught foreign exception`, also with #22091 applied (measured on macOS 27.2.1 under Rosetta 2). On Linux and Windows libc's runtime takes these catches and nests them.
