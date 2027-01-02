# libc

## add Functional

- [Host cleanups on macOS](../../../core/libs/prx/libc/src/exception/Exports.cpp) (libc) - libc exports `_Unwind_Resume` on macOS: a cleanup in a host image linked against libc continues an unwind that libc's unwinder started through that unwinder, and any other through libSystem's. A host image that does not link libc, such as a system framework, binds libSystem's `_Unwind_Resume`, which cannot continue a guest exception's unwind. A guest exception that a host `throw;` rethrows goes through libc++abi and libSystem's unwinder, where only a `catch (...)` catches it. Each thread keeps the last 64 cleanups libc's unwinder entered that have not resumed yet; an older one resumes through libSystem's unwinder.
