# shader

## add Functional

- [One-, two- and three-source MUBUF formatted stores](../../../core/shader/recompiler/Translation/src/MemoryInstructions/BufferInstructions.cpp) on gfx1010 (RX 5700 XT, Windows driver 32.0.21045.29003) behaved as if missing source components were zero before channel selection. With X,Y,Z,W or W,Z,Y,X selectors, raw stores to 8_8_8_8_UINT and 32_32_32_32_UINT replaced the whole element, including the zero channels. Reversing the selectors for a single source x stored (0,0,0,x). For 16_16_UINT all three widths stored (x,0) with identity and (0,x) with reversal. For 32_UINT they stored x with identity and zero with reversal. The four-source controls instead selected w for those missing-w cases. The recompiler does the same. Measured with the [hardware oracle](../HW_ORACLE.md), 32 lanes per case, with each 16-byte slot prefilled with 0xAB. The PS5's gfx1013 is unmeasured.
