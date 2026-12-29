# libc

## add Functional

- [libc++ error_condition::message and __throw_bad_alloc](../../../core/libs/prx/libc/src/exception/StandardExceptions.cpp) (libc) - follow LLVM libc++ 17.0.6 (`system_error.cpp`, `new.cpp`), not a console module. The exports of a title's libc++ are not measured. A null error condition or category throws `std::invalid_argument`, where libc++ crashes.
