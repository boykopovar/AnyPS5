# libSceIcu

## add Functional

- [ures_swap](../../../core/libs/prx/libSceIcu/DataSwap.cpp) (libSceIcu) - not compared on a console. It calls ICU 78.1's `ures_swap` with the same host copy of the guest's `UDataSwapper` as the other ICU data swappers, and collation binaries inside a bundle go through 78.1's `ucol_swap` as with `ucol_swap_nid_postfix`. 78.1's `ures_swap` matches ICU 68.2 except that it frees its resource tracking table on the error paths after the key and 16-bit unit swaps, where 68.2 leaks it; results are the same. Its tracking and sorting tables come from the host allocator, not from functions set with `u_setMemoryFunctions`. Only big-endian ASCII `.res` files from ICU4J were swapped in tests.
