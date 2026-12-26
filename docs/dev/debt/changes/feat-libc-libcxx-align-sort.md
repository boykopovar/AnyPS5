# libc

## add Functional

- [libc++ align, __sort and from_time_t](../../../core/libs/prx/libc/src/LibcxxAlign.cpp) (libc) - `align`, the `__sort` instances for `unsigned long` and `char` and `system_clock::from_time_t`, imported by RetroArch cores (PPSA99169, #5927), follow LLVM libc++ 17.0.6 (`memory.cpp`, `algorithm.cpp`, `chrono.cpp`). `system_clock` counts microseconds, as `now` and `to_time_t` do here. The firmware provider and full title behavior are unmeasured.
