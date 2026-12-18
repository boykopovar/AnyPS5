# libc

## add Unknown function info

- [std::__1::__shared_mutex_base fast-path state layout](../../../core/libs/prx/libc/src/LibcxxSharedMutex.cpp) (libc) reserves bit 30 of `__state_` as `gate1WaiterBit` (reducing the reader mask to `0x3fffffff`) and updates `__state_` atomically outside `__mut_` on uncontended paths. Inline libc++ `shared_timed_mutex` header templates (`try_lock_until`, `try_lock_shared_until`) modify `__state_` non-atomically under `__mut_` with `__n_readers_ = 0x7fffffff` and never set bit 30, so `shared_timed_mutex` cannot be layered directly on top of this fast path without changing the state layout (no `shared_timed_mutex` export is currently implemented).
