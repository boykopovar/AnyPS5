# libc

## add Functional

- [sincos and sincosf](../../../core/libs/prx/libc/src/Math.cpp) (libc) store their two results through the guest pointers directly, without a checked guest copy: titles call them every frame and a checked copy costs a `GuestArena::HostWrite` per output (and a `VirtualQuery` walk on Windows), so an unmapped or read-only destination faults instead of throwing. `remquo` and `remquof` write their quotient through a checked copy and throw `std::invalid_argument` for an unwritable destination
