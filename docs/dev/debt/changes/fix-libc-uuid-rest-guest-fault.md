# libc

## add Unknown function info

- [uuid_compare, uuid_equal, uuid_is_nil, uuid_hash, uuid_create_nil, uuid_from_string and uuid_to_string](../../../core/libs/prx/libc/src/Uuid.cpp) (libc) raise `GuestFault_nid_no_patch` for an unreadable uuid or text or an unwritable uuid, `status` or `char **` argument, as the FreeBSD 11.4 code dereferences them directly ([uuid_from_string.c](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/uuid/uuid_from_string.c)); the console was not measured. A null uuid still counts as nil, but a null destination of `uuid_create_nil` (and of `uuid_from_string` for null or empty text) now faults like FreeBSD's memset. `uuid_from_string` writes the parsed uuid in one piece, while FreeBSD can leave a partial value on a failed scan. `uuid_compare` and `uuid_equal` read both uuids first, so a uuid ending at an unreadable page can fault where FreeBSD stops earlier.
