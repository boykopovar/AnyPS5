# libkernel

## add Functional

- [clock_gettime and clock_getres](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel) - non-null unwritable output pointers return `EFAULT` (`SCE_KERNEL_ERROR_EFAULT` through the SCE wrappers) as a host-safety fallback; console behavior is unmeasured. An invalid clock id still returns `EINVAL` or `EIO` before writing a non-null output, while `clock_getres` with a null output returns 0 before checking the id.
