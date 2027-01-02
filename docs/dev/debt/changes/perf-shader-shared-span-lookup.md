# shader

## add Functional

- [BDA span reads that share one lookup](../../../core/shader/recompiler/SpirvBackend/src/SpirvBdaRead.cpp) (shader recompiler) - measured on one GPU (RX 9070, Windows, driver 26.12.1) and used on AMD's proprietary driver only, in shaders with at least 96 non-coherent span reads in their program (the recorded parts that compiled faster have 114 to 138; the gain below that was not measured); `APS5_NO_SHARED_BDA_SPAN_LOOKUP=1` keeps the other shape there. Non-coherent span reads look the whole span up, and each byte of the fallback, from one call in one loop, then call `load_bda_span` after the loop. Other drivers keep the single selection of the "BDA span reads" entry, because two other shapes of these reads hung NVIDIA drivers ([#3291](https://github.com/boykopovar/AnyPS5/issues/3291), [#4975](https://github.com/boykopovar/AnyPS5/issues/4975)) and this one was never run there. Coherent reads keep that selection on every driver.
