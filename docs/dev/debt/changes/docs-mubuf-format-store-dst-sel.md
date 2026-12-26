# shader

## add Functional

- [`buffer_store_format_*`](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) selects stored channels by the V# DST_SEL, but the PS5's gfx1013 and the reserved DST_SEL values 2 and 3 are not measured. With and without D16, one-, two- and four-channel formats follow the rule recorded for `StoreTexel` image stores; in a three-channel format each channel takes the source or constant its own DST_SEL field names. `tbuffer_store_format_*` ignores DST_SEL. Measured with the [hardware oracle](../HW_ORACLE.md) on RDNA1 (gfx1010) and RDNA2 (gfx1036), AMD Windows driver 32.0.21045.29003, for formats 1 to 77, all 1296 tuples of the other DST_SEL values and one to four source components: no mismatch.
