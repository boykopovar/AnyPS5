# libc

## change [__std_find_trivial_unsized_N]

- [__std_find_trivial_unsized_N](../../../core/libs/prx/libc/src/VectorAlgorithms.cpp) (libc) - matches the `libc.prx` bundled with PPSA08427 (disassembly, and that binary run side by side on random inputs): when nothing matches between `first` and the end of its 32-byte-aligned block, the console rescans that whole block without masking and so can return a match up to 31 bytes before `first`. The `guest_vector_algorithms` test pins that rescan for 1-, 2-, 4- and 8-byte elements, including a match before `first` and a later-block control.
