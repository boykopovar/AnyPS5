# shader

## add Functional

- [gfx1013-only memory forms](../../../core/shader/recompiler/RdnaDecoder/src/RdnaMemoryOpDecoder.cpp) (shader recompiler) - scratch forms are wave-uniform: address = SGPR/VCC base pair + unsigned SOFFSET*64 + signed immediate minus the scratch stride (low 2 bits unmasked); all lanes name one slot (aliases lane 0), loads broadcast lane 0 (`ReadFirstLane`), stores use a uniform predicate. The *64 scale follows AMD's Vega ISA; console adherence and wave-relative vs absolute base are unmeasured on PS5. Stride is the per-thread size, compute only: graphics still throws at tracking, a spanned wave hits its half's first lane (inferred). Other 21 forms and 52 SMEM atomics become shared atomics and stores; an SMEM atomic reads SDST when GLC is 0, returns the old value when GLC is 1 (LLVM `Constraints = "$sdst = $sdata"`), compare-swap reads the pair after the data. Closes when: scratch size and addressing confirmed.
