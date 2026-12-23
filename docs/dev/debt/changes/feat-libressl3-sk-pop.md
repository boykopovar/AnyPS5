# libSceLibreSsl3

## add Functional

- [sk_pop](../../../core/libs/prx/libSceLibreSsl3/src/Stack.cpp) (libSceLibreSsl3) - nothing is checked on the console. It follows [LibreSSL 2.5.4](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/stack/stack.c) `stack.c` on the 32-byte `LibreSslStack`: it reads `num` at offset 0 and `data` at offset 8, returns the element at `data + (num - 1) * 8`, then writes `num - 1` to offset 0. It leaves the slot, `sorted` and the element as they are. A null stack or a count of 0 or less answers null and writes nothing. Where LibreSSL reads through a null element array or cannot reach the guest memory, it throws `std::invalid_argument` and keeps `errno`. Closes when: compared with the console.
