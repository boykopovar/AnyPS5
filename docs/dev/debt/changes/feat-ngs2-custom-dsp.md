# libSceNgs2.native

## change [NGS2 custom Delay]

- [NGS2 custom Delay](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) (libSceNgs2.native, 0x1d) - implements multi-tap delay line DSP and `0x40001dxx` voice controls (unconfigured delay retains pass-through compatibility for Void Terrarium). Only one-buffer custom submixers with no module state are accepted. Explicit options have 20 bytes. An omitted option selects type 1, eight taps and a 20,000 ms limit, as the [12.70 module setup at 0x30b80](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6391072574) specifies. Multiple invalid fields, nonfinite lengths, nonzero reserved words, position bits 5-7, and other rack/state shapes still throw. Exact console Delay parameter layout and DSP are unmeasured. Closes when: measured on a PS5.

## change [NGS2 custom module ids]

- [NGS2 custom module ids](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) (libSceNgs2.native) - Convolution (0x23) uses partitioned FFT overlap-add for one-buffer custom submixers with 0 or 64 bytes of state and `0x400023xx` controls. It accepts a null, 4-byte or 64-byte option and refuses other sizes. The host caps the IR at 768,000 samples (16 s at 48 kHz) before allocation to bound memory and per-grain work. Per [fma-rc's 12.70 module reading](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6294323150), creation returns `0x804A8302` for a wrong nonzero state size, and `0x804A8013`, `0x804A8099` and `0x804A8098` for a bad Reverb option size or word and PitchShift word. Check order, Gain option errors, missing Reverb options, and the exact console Convolution control, option, state layouts and IR limit remain unverified. Closes when measured on a PS5.
