# libSceLibreSsl3

## change [OBJ_cmp]

- [OBJ_cmp](../../../core/libs/prx/libSceLibreSsl3/src/ObjCmp.cpp) (libSceLibreSsl3) - unequal lengths return their difference before any sign check, as [`obj_lib.c`](https://github.com/libressl/openbsd/blob/bc9483725c5815efb64b6d9acc52fc5fba139212/src/lib/libcrypto/objects/obj_lib.c) subtracts them before reading data; the difference is computed in 64 bits and throws `std::overflow_error` when it does not fit in `int`, where LibreSSL's subtraction is undefined, and only equal negative lengths, which reach LibreSSL's `memcmp`, throw `std::invalid_argument`. Both objects are read with `GuestCopyIn_nid_no_patch` and their encoded bytes compared in 4096-byte checked chunks, so an unreadable object or range throws that same exception, `errno` preserved, instead of faulting the host; the console's behaviour on unmapped memory is unmeasured. Closes when: compared with the console.
