# libc

## add Functional

- [standard exception constructors and exception_ptr members](../../../core/libs/prx/libc/src/exception/StandardExceptions.cpp) (libc) - a null, unmapped, read-only or page-straddling `self` (and, for `logic_error`/`runtime_error`, an unreadable message or copy source) calls `GuestFault_nid_no_patch`; `__cxa_exception_type` still returns null for a null `self`. Console fault behaviour for these inputs is unmeasured.
