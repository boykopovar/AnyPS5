# shader

## add Functional

- [Two-bit SNORM buffer stores](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvFormatConvert.cpp) (the 2-bit component of `2_10_10_10_SNORM` and `10_10_10_2_SNORM` in formatted buffer stores, measured through `tbuffer_store_format`) - the PS5's gfx1013 is not measured. A magnitude of at least 0.5 stores 1 with the value's sign and anything smaller, and NaN, stores 0, so 0.5 and -0.5 round away from zero, unlike the nearest-even rounding of the wider SNORM components; measured on RDNA2 (gfx1036, AMD Windows driver 31.0.22044.1) and pinned in `agc_driver_buffer_format_store_two_bit_snorm`. Image stores to both formats behaved the same way as the buffer stores: a magnitude of at least 0.5 stored 1 with the value's sign, anything smaller and NaN stored 0, the wider components rounded to nearest even, and all 512 stores over 64 values matched the pinned result.
