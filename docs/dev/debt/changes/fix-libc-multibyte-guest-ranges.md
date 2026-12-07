# libc

## add Functional

- [`mbsrtowcs` and `mbstowcs`](../../../core/libs/prx/libc/src/Multibyte.cpp) (libc) read the source one byte at a time through `GuestCopyIn_nid_no_patch` and write each wide character and the source slot through `GuestCopyOut_nid_no_patch`; an unreadable source, source slot or destination calls `GuestFault_nid_no_patch`, as the console faults on those pointers. A destination that stops accepting writes keeps the characters already stored. A null source slot is terminal and clears the state. A slot write that is refused or throws restores the entry state, and a write that spans a page boundary is validated for its whole range before the first byte, so the slot is never half written. Closes when: compared with the console.
