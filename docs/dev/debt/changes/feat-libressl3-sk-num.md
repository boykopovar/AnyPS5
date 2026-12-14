# libSceLibreSsl3

## add Functional

- [sk_num](../../../core/libs/prx/libSceLibreSsl3/src/Stack.cpp) (libSceLibreSsl3) - nothing is checked on the console. The getter takes `const LibreSslStack*`, copies the 32-byte stack in with a checked guest read, and returns `num` at offset 0, as [LibreSSL 2.5.4](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/stack/stack.c) `stack.c` does. A null stack answers -1, as the parent does. A negative count is returned as stored. An unreadable stack throws `std::invalid_argument`, and the saved `errno` is put back. The `_nid_disambig1` name keeps the NID `omT5ldW9X3E` while `libSceLibreSsl` declares the plain name. Closes when: compared with the console.
