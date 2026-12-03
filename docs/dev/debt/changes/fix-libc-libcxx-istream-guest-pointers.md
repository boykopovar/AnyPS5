# libc

## add Functional

- [`std::__1::basic_istream` guest pointer, callback, and tie-cycle checks](../../../core/libs/prx/libc/src/LibcxxIstream.cpp) (libc) - computes guest field addresses via `offsetof` with overflow checks, checks vtable pointer underflow and virtual-base offset arithmetic in `IosOf`, verifies `StreambufMethods` callbacks point to executable memory before invoking them, guards `getCurrent` +/- 1 arithmetic, detects cyclic `tie` chains in `Flush`, and preserves `errno`, throwing `std::invalid_argument` on invalid pointers/callbacks/cycles instead of faulting; PS5 firmware faults or overflows the stack on invalid streams and its behavior is not measured on a console.
