# libSceNgs2.native

## add Functional

- [NGS2 native custom sampler buffers](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) - The one-buffer restriction on samplers now applies only to the PS4 library. For rack `0x4001`, [13.60 console tests](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-7600948215) confirm creation with up to four buffers. Rendering uses the existing module and port routing, following the [12.70 module reading](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6391072574) for UserFx copies, clearing and processing order. In multi-buffer samplers, filters run at their module position, including after other effects. The native single-buffer restriction on a filter after another effect remains. Multi-buffer sampler transitions, UserFx callbacks, UserFx2, PitchShift, Delay and Convolution still throw. The console audio output, initial player buffer and disabled filter copies have not been compared with hardware.
