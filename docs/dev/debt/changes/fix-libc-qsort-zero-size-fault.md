# libc

## change [qsort]

- [qsort](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) follows the `libc.prx` that titles ship, read from disassembly of the copies of PPSA13934, PPSA07923 and PPSA05916 and checked by running them side by side (460,000 random sorts gave the same comparator calls in the same order and result), not measured on a console. It is an introsort in the shape of Dinkumware's `std::sort`: from 33 elements a three-way partition around a median of three, or of nine from 42 elements with a step of `(n - 1) / 8 + 1`, looping on the larger side; a heap sort once a division budget, starting at n and cut to `budget / 2 + budget / 4` at each partition, reaches 0; and an insertion sort below 33 elements, which keeps elements that compare equal in their order. A null array or comparator returns at once, as there. A zero element size with 33 or more elements faults through `GuestFault_nid_no_patch`, where the console divides by zero
