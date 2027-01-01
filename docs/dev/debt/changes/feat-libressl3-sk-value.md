# libSceLibreSsl3

## add Functional

- [sk_value](../../../core/libs/prx/libSceLibreSsl3/src/Stack.cpp) (libSceLibreSsl3) - nothing is checked on the console. The getter takes `const LibreSslStack*` and an index, copies the 32-byte stack in with a checked guest read, and reads the element pointer at `data + index * 8`. `data` is at offset 8 of the stack, as [LibreSSL 2.5.4](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/stack/stack.c) `stack.c` does. A null stack, a negative index or an index at or above `num` answers null, as the parent does. An unreadable stack, a null element array or an unreadable element throws `std::invalid_argument`, and the saved `errno` is put back. The `_nid_disambig1` name keeps the NID `izfIVmcJB4o` while `libSceLibreSsl` declares the plain name. Closes when: compared with the console.
