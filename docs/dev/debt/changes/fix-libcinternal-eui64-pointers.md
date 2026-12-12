# libSceLibcInternal

## add Functional

- [eui64_aton, eui64_ntoa](../../../core/libs/prx/libSceLibcInternal/Eui64.cpp) (libSceLibcInternal) follow [FreeBSD 11.4 `eui64.c`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/net/eui64.c), which dereferences its text, identifier and buffer pointers without a check, so an unreadable or unwritable one faults the guest here; a console was not measured. `eui64_aton` reads the text up to its terminator, at most 1024 bytes, where `sscanf` stops after the last octet, so a valid prefix followed by an unreadable page faults here, and a text of 1024 bytes or more returns -1 instead of being parsed. It writes the identifier once after parsing and `eui64_ntoa` writes the text and its terminator at once, where FreeBSD stores them in sequence. A null identifier returns -1 and so does a null buffer; a null text pointer to `eui64_aton` throws, as before.
