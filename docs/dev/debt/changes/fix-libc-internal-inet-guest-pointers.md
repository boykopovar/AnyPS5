# libSceLibcInternal

## add Functional

- [inet_aton, inet_addr, and inet_network](../../../core/libs/prx/libSceLibcInternal/Inet.cpp) read guest text through `GuestCopyIn_nid_no_patch` only as far as the FreeBSD parser reads it and preserve `errno` around guest memory checks; an unreadable byte the parser reaches faults through `GuestFault_nid_no_patch`, as the FreeBSD code reads the text in place.
