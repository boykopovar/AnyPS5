# libSceLibreSsl3

## change [OBJ_cmp]

- [OBJ_cmp](../../../core/libs/prx/libSceLibreSsl3/src/ObjCmp.cpp) (libSceLibreSsl3) - PS5 behavior and the console object layout are not verified, the library's LibreSSL version is not verified, a byte mismatch reports the difference of the two unsigned bytes rather than the console's `memcmp` result, and behavior on unmapped memory is unmeasured. The 40-byte LP64 `ASN1_OBJECT` layout follows the public [LibreSSL `obj_lib.c`](https://github.com/libressl/openbsd/blob/bc9483725c5815efb64b6d9acc52fc5fba139212/src/lib/libcrypto/objects/obj_lib.c). Unequal lengths return their difference before any sign check, computed in 64 bits (`std::overflow_error` when it does not fit `int`); equal negative lengths throw `std::invalid_argument`. Both objects are read with `GuestCopyIn_nid_no_patch` in 4096-byte checked chunks, so unreadable memory throws with `errno` preserved.
