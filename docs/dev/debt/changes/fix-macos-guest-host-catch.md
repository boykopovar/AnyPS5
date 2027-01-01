# libc

## add Functional

- [Guest exceptions in macOS host catches](../../../core/libs/prx/libc/src/exception/Runtime.cpp) (libc) - libc++abi treats these exceptions as foreign, so a host catch of a guest exception inside another host catch still terminates, an exception rethrown inside a host catch and caught again there is released when the inner catch ends, and a catch by a base at a nonzero offset gets the unadjusted object.
