# libc

## add Unknown function info

- [uuid_enc_le, uuid_enc_be, uuid_dec_le and uuid_dec_be](../../../core/libs/prx/libc/src/Uuid.cpp) (libc) raise `GuestFault_nid_no_patch` for a null or unreadable source or an unwritable destination, as the FreeBSD 11.4 code they follow faults at its first access ([uuid_stream.c](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/uuid/uuid_stream.c) lines 61 to 82); the console was not measured. `GuestCopyOut` writes region by region, so a destination whose later part cannot be written can keep a written prefix, as FreeBSD stores field by field.
