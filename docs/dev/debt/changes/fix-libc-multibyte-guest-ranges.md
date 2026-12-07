# libc

## add Functional

- [`mbsrtowcs` and `mbstowcs`](../../../core/libs/prx/libc/src/Multibyte.cpp) (libc) read the source string one byte at a time through `GuestCopyIn_nid_no_patch`, write each wide character through `GuestCopyOut_nid_no_patch`, and read and store the `mbsrtowcs` source slot through the same pair, returning `(size_t)-1` with `errno` 14 for an unreadable source, source slot or destination instead of faulting the host. A destination that stops accepting writes after some characters leaves those characters stored. A length query (null destination) leaves the source slot untouched, and a failed slot write restores the entry conversion state, so the call can be repeated with the caller's unchanged pointer and state. This is a host-safety fallback; the console reads and writes those pointers directly and faults on them, and its behaviour is not measured. Closes when: compared with the console.
