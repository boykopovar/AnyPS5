# libc

## change [Exception runtime on macOS]

- [Exception runtime on macOS](../../../core/libs/prx/libc/src/exception/Exports.cpp) (libc) - on macOS an exception that a library throws with a plain `throw` goes through libc++abi, because the host keeps libc++abi there, while on Linux and Windows libc's runtime takes these throws. When nothing catches it, libc's host terminate handler runs the guest's `std::set_terminate` handler and writes the run report, but the guest's `__cxa_current_exception_type` and `__cxa_current_primary_exception` see no exception there, so a guest handler cannot read the type through them. The `SIGALRM` expiry of `alarm` and `setitimer` throws through the guest runtime on macOS
