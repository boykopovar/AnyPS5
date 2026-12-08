# libc

## add Unknown function info

- [uuid_enc_le, uuid_enc_be, uuid_dec_le and uuid_dec_be](../../../core/libs/prx/libc/src/Uuid.cpp) (libc) raise `GuestFault_nid_no_patch` for a null or unreadable source or an unwritable destination, as the FreeBSD 11.4 code they follow faults at its first access ([uuid_stream.c](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/uuid/uuid_stream.c) lines 61 to 82); the console was not measured. The whole destination is checked before a byte is written, where FreeBSD stores field by field and leaves a written prefix when the destination turns read-only partway; another thread changing the mapping between the check and the copy is not covered.
