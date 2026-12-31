# libc

## add Functional

- [libc++ future<void>::get and exception_ptr assignment](../../../core/libs/prx/libc/src/LibcxxFuture.cpp) (libc) - `future<void>::get`, `~shared_future<void>`, `__assoc_sub_state` `copy` and `__execute`, the `future_error` vtable and [`exception_ptr` assignment](../../../core/libs/prx/libc/src/exception/ExceptionPointer.cpp) follow LLVM libc++ 17.0.6; `exception_ptr::__from_native_exception_pointer`, which that release does not have, follows LLVM 18. Not measured on a console. `get` on a future without a state throws `std::invalid_argument`; in libc++ that is undefined.
