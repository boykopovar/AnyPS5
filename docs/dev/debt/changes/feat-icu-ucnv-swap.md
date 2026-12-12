# libSceIcu

## add Functional

- [ucnv_swap](../../../core/libs/prx/libSceIcu/DataSwap.cpp) (libSceIcu) - not compared on a console. It calls ICU 78.1's `ucnv_swap` with the same host copy of the guest's `UDataSwapper` as the other ICU data swappers. 78.1's `ucnv_swap`, which also swaps the MBCS extension tables, matches ICU 68.2 except that it does not form an out-of-range pointer when preflighting with a null `outData`; results are the same. Only big-endian ASCII `.cnv` files from ICU4J were swapped in tests, so no MBCS version 5 file (`makeconv --small`) was swapped successfully.
