# shader

## add Functional

- [Packed stores to SINT images](../../../core/shader/recompiler/SpirvBackend/src/SpirvImageEmitter.cpp) (`image_store_pck`) write the data bits of each component unchanged through a UINT view, without the saturation of `image_store`: 16_SINT, 8_8_SINT, 16_16_SINT, 8_SINT, 8_8_8_8_SINT and 16_16_16_16_SINT. As measured on RDNA2 (gfx1036 with the [hardware oracle](../HW_ORACLE.md), coarse-grained memory; DMASK 0x1, 0x3, 0xF, 0x5 and 0xA, 32 values per format, extending the earlier DMASK 0x1/0x3 data), each enabled 32-bit texel word takes the next data dword: 8_SINT and 8_8_8_8_SINT use word 0 only, so DMASK bit 0 clear zeroes them, and 16_16_16_16_SINT uses word 0 for x, y and word 1 for z, w. The 32-bit SINT formats did already. The PS5's gfx1013 is not measured.
