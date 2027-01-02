# libSceNgs2.native

## change [NGS2 streaming PCM waveforms]

- [NGS2 streaming PCM waveforms](../../../core/libs/prx/libSceNgs2.native/src/Voice.cpp) (libSceNgs2.native) - partial streams outside signed 16-bit and little-endian float32, skipped samples, repeats and partial frames still throw under the existing restrictions, except the size of a first `APPEND` block on a native stereo 16-bit voice with nothing queued (see NGS2 waveform block flags). PS4 streaming is unchanged. PPSA21402 queues one block declaring the whole track with `CONTINUE`, then `APPEND` pieces. The native 16-bit and float32 paths start on a short whole-frame block, ignore appended `num_samples`, wait silent and EMPTY while `CONTINUE` is set, and end at the declared length or the final appended data. This follows firmware 3.20 and 4.03 module runs on a PC, not console hardware. The float32 path has a host regression using explicit samples and state expectations.
