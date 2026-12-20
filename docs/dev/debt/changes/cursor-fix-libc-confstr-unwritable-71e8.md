# libc

## add Unknown function info

- [confstr](../../../core/libs/prx/libc/src/Confstr.cpp) (libc) - a non-null buffer that cannot hold the bytes `confstr` would store returns 0 with errno 14 and is left unchanged, instead of faulting the host. The console result for unmapped memory is unmeasured.
