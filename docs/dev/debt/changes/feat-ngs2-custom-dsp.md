# libSceNgs2.native

## change [NGS2 custom Delay]

- [NGS2 custom Delay](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) (libSceNgs2.native, 0x1d) - implements multi-tap delay line DSP and `0x40001dxx` voice controls (unconfigured delay retains pass-through compatibility for Void Terrarium). Only one-buffer custom submixers with no module state and a 20-byte option are accepted; null options, multiple invalid fields, nonfinite lengths, nonzero reserved words, position bits 5-7, and other rack/state shapes still throw. Exact console Delay parameter layout and DSP are unmeasured. Closes when: measured on a PS5.

## change [NGS2 custom module ids]

- [NGS2 custom module ids](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) (libSceNgs2.native) - Convolution (0x23) implements partitioned FFT overlap-add convolution on one-buffer custom submixer racks with state size 0 or 64 and `0x400023xx` voice controls; non-submixer racks, multiple buffers, invalid state sizes, and option size < 4 still throw or return `0x804A8302`. Per [fma-rc's 12.70 module reading](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6294323150), creation returns `0x804A8302` for a wrong non-zero state size, and `0x804A8013`, `0x804A8099` and `0x804A8098` for a bad Reverb option size or word and PitchShift word. Unknown: check order, errors for a Gain option, missing Reverb options, and exact console Convolution parameter/option/state layouts. Closes when: measured on a PS5.
