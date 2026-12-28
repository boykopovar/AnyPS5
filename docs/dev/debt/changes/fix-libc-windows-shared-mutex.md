# shader

## change [Recompiler.cpp]

- winpthreads initializes a statically initialized rwlock on its first lock and fails a concurrent first lock with `EINVAL`, which `std::shared_mutex` and `std::shared_timed_mutex` ignore, so that lock does not exclude. Every winpthreads rwlock call also takes one process-wide spin lock that never yields: a holder that loses its processor to spinning threads of higher priority stops them all. The host `std::shared_mutex` objects in [Recompiler.cpp](../../../core/shader/recompiler/Recompiler.cpp) are only locked once when created and still take the spin lock; changing that file changes the shader cache version. A new host reader/writer lock used on Windows takes `PrimedSharedMutex` in [PrimedSharedMutex.hpp](../../../core/libs/prx/libc/include/PrimedSharedMutex.hpp), a slim reader/writer lock that has neither problem.
