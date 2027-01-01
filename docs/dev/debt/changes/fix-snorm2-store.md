# shader

## add Functional

- [Two-bit SNORM buffer stores](../../../core/shader/recompiler/SpirvBackend/src/SpirvMemory/SpirvFormatConvert.cpp) (the 2-bit component of `2_10_10_10_SNORM` and `10_10_10_2_SNORM` in formatted buffer stores, measured through `tbuffer_store_format`) - the PS5's gfx1013 is not measured. A magnitude of at least 0.5 stores 1 with the value's sign and anything smaller, and NaN, stores 0, so 0.5 and -0.5 round away from zero, unlike the nearest-even rounding of the wider SNORM components; measured on RDNA2 (gfx1036) and pinned in `agc_driver_buffer_format_store_two_bit_snorm`. Measured on RDNA2 (gfx1036, AMD Windows driver 31.0.22044.1), 2D `image_store` to both formats behaved the same way: all 512 stores over 64 values matched the SNORM formula (2-bit away from zero at ±0.5, 0 for smaller/NaN; 10-bit nearest-even) and all 80 stores over the 20 pinned values matched the buffer pins; other image dimensions are not measured.
