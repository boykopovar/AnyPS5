# libSceNgs2.native

## add Functional

- [Custom Convolution routing](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) supports a source and a destination in a multi-buffer custom submixer. A submixer keeps its convolution history across render grain changes. A sampler still resets its history on a grain change. The DSP output, grain changes and the unconfigured module's pass-through are unverified on console. Convolution with a nonzero extra buffer still throws.
