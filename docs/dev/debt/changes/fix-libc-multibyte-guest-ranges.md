# libc

## add Functional

- [`mbsrtowcs` and `mbstowcs`](../../../core/libs/prx/libc/src/Multibyte.cpp) (libc) read the source string one byte at a time through `GuestCopyIn_nid_no_patch`, write each wide character through `GuestCopyOut_nid_no_patch`, and read and store the `mbsrtowcs` source slot through the same pair; an unreadable source, source slot or destination calls `GuestFault_nid_no_patch`, as the console faults on those pointers. A destination that stops accepting writes after some characters leaves those characters stored. A length query (null destination) leaves the source slot untouched, and a failed slot write restores the entry conversion state before the fault. Closes when: compared with the console.
