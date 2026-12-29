# libSceNgs2.native

## add Unknown function info

- [Custom mastering peak-meter state](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) implements active peak and RMS queries. [Firmware 13.590.001 measurements](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6792157201) report a 172-byte state with seven equal floats beginning at byte 16 for a uniform six-channel signal, and the channel count at byte 168. The local model places the per-channel values first, then their maximum, based on [the 12.70 PeakMeter analysis](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6391072574). The exact order for unequal channels, the extra float's meaning, modes on the legacy library and observable behavior in a retail title remain unverified.
