# libSceNgs2.native

## change [NGS2 peak meter]

- [NGS2 peak meter](../../../core/libs/prx/libSceNgs2.native/src/Render.cpp) - Console history across grain size changes and submixer resets is unmeasured. AnyPS5 retains the last `num_peak_meter_blocks` grains (1 to 256, else `0x804A8092`) across size changes. Each channel stores absolute peaks or sums of squares after voice processing. RMS uses the total frame count in the filled slots. The largest channel reading is `peak_height`. Controls `0x10000009` (sampler) and `0x20000005` (submixer) set the mode at offset 8 (0 off, 1 peak, 2 RMS, else `0x804A8093`). Changing mode clears history. [Firmware 13.42](https://github.com/boykopovar/AnyPS5/pull/11354#issuecomment-6416545468) confirmed offset 12 in both voice states (alternating 16384/0 PCM gave peak 0.5 and RMS 0.353553, other words in the first 28 bytes unchanged). Sampler SETUP turned the meter off.
