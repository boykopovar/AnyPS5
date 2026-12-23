# libSceNgs2.native

## add Functional

- [Native custom sampler Convolution](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) (module 0x23) accepts single-buffer racks using the existing partitioned FFT processing. [PS5 firmware 13.60](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-7600948215) measured creation of the Gain + Convolution rack seen in PPSA04540, including its 64-byte state and the offset-0 refusal. The sampler uses one-based positions as its Gain control does. The Convolution control layout, option contents, DSP and error precedence on PS5 remain unverified. A possible nonzero convolution tail past natural source end throws until the console's lifetime and output behavior are established. Multi-buffer samplers and PS4 sampler convolution remain unsupported. The host test uses the reported synthetic 512-sample impulse response case and verifies both active-grain peaks.
